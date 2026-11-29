#!/usr/bin/env python3
"""The GitHub Action's helpers for an App Store release (.github/workflows/app-release.yml).

  python3 tools/app_release.py plan [--ignore-bench-check]       can it release now; prints release, version, build, reason
  python3 tools/app_release.py submit --version 1.0.1 --build 5  wait for Apple to process the upload, then send it to review

Both talk to the App Store Connect API with the key in ASC_KEY_ID, ASC_ISSUER_ID and ASC_KEY_PATH. How a release
works: docs/developer/app-store.md, "Automatic releases".
"""
import argparse, base64, json, os, re, subprocess, sys, time, urllib.error, urllib.parse, urllib.request

import app_listing

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
API = 'https://api.appstoreconnect.apple.com'
BUNDLE_ID = 'app.tilt.blinds'
TAG = 'app-v'                       # app-v1.0.1: the commit a release was built from
# What ends up in the app. A change elsewhere (tests, screenshots, docs, the release notes alone) releases nothing.
APP_PATHS = ('app/Tilt/Tilt/', 'app/Tilt/Shared/', 'app/Tilt/TiltWidget/', 'app/Tilt/TiltAlerts/',
             'app/Tilt/Tilt.xcodeproj/', 'app/Tilt/Info.plist', 'app/Tilt/Tilt.entitlements',
             'app/Tilt/TiltWidget.entitlements', 'app/Tilt/TiltWidget-Info.plist', 'app/Tilt/TiltAlerts-Info.plist')
RELEASED = {'READY_FOR_SALE', 'READY_FOR_DISTRIBUTION', 'REPLACED_WITH_NEW_VERSION', 'REMOVED_FROM_SALE',
            'DEVELOPER_REMOVED_FROM_SALE'}
# Ours to fill in and send. READY_FOR_REVIEW: a run stopped after adding it to a submission, before sending that.
EDITABLE = {'PREPARE_FOR_SUBMISSION', 'DEVELOPER_REJECTED', 'INVALID_BINARY', 'READY_FOR_REVIEW'}
REJECTED = {'REJECTED', 'METADATA_REJECTED'}                                    # the owner reads Apple's reasons first


def jwt(key_id, issuer, key_path, now):
    """A 15-minute App Store Connect token, signed with the .p8 key."""
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec, utils

    def b64(data):
        return base64.urlsafe_b64encode(data).rstrip(b'=').decode()

    head = {'alg': 'ES256', 'kid': key_id, 'typ': 'JWT'}
    body = {'iss': issuer, 'iat': int(now), 'exp': int(now) + 900, 'aud': 'appstoreconnect-v1'}
    signed = b64(json.dumps(head).encode()) + '.' + b64(json.dumps(body).encode())
    with open(key_path, 'rb') as f:
        key = serialization.load_pem_private_key(f.read(), None)
    r, s = utils.decode_dss_signature(key.sign(signed.encode(), ec.ECDSA(hashes.SHA256())))
    return signed + '.' + b64(r.to_bytes(32, 'big') + s.to_bytes(32, 'big'))


def call(method, path, query=None, body=None):
    """One App Store Connect request; the decoded answer ({} when there is none)."""
    url = API + path + ('?' + urllib.parse.urlencode(query) if query else '')
    token = jwt(os.environ['ASC_KEY_ID'], os.environ['ASC_ISSUER_ID'], os.environ['ASC_KEY_PATH'], time.time())
    request = urllib.request.Request(url, method=method, data=None if body is None else json.dumps(body).encode(),
                                     headers={'Authorization': 'Bearer ' + token, 'Content-Type': 'application/json'})
    try:
        with urllib.request.urlopen(request, timeout=60) as answer:
            text = answer.read()
    except urllib.error.HTTPError as error:
        raise SystemExit('App Store Connect said %s to %s %s: %s' %
                         (error.code, method, path, error.read().decode(errors='replace'))) from None
    return json.loads(text) if text else {}


def link(kind, ident):
    return {'data': {'type': kind, 'id': ident}}


def app_id(api):
    for app in api('GET', '/v1/apps', {'filter[bundleId]': BUNDLE_ID})['data']:
        if app['attributes']['bundleId'] == BUNDLE_ID:          # the filter also matches longer bundle ids
            return app['id']
    raise SystemExit('no app %s in App Store Connect for this key' % BUNDLE_ID)


def versions(api, app):
    """[(id, version string, state)] for every iPhone version."""
    found = api('GET', '/v1/apps/%s/appStoreVersions' % app, {'filter[platform]': 'IOS', 'limit': 200})['data']
    return [(v['id'], v['attributes']['versionString'],
             v['attributes'].get('appVersionState') or v['attributes'].get('appStoreState')) for v in found]


def number(version):
    parts = [int(p) for p in version.split('.')]
    return tuple(parts + [0] * (3 - len(parts)))


def next_version(listed, in_code):
    """The version to release: the one already open, else one patch above the newest released. A higher
    MARKETING_VERSION in the project wins, which is how a bigger step (1.1) is made."""
    open_ones = [v for _, v, state in listed if state in EDITABLE]
    if open_ones:
        best = max(open_ones, key=number)
    else:
        major, minor, patch = number(max((v for _, v, state in listed if state in RELEASED), key=number))
        best = '%d.%d.%d' % (major, minor, patch + 1)
    return in_code if number(in_code) > number(best) else best


def next_build(api, app):
    builds = api('GET', '/v1/builds', {'filter[app]': app, 'sort': '-uploadedDate', 'limit': 200})['data']
    return max([int(b['attributes']['version'].split('.')[0]) for b in builds] + [0]) + 1


def code_version(root=ROOT):
    with open(os.path.join(root, 'app/Tilt/Tilt.xcodeproj/project.pbxproj')) as f:
        return max(re.findall(r'MARKETING_VERSION = ([0-9.]+);', f.read()), key=number)


def in_app(path):
    return any(path == p or (p.endswith('/') and path.startswith(p)) for p in APP_PATHS)


def run(*command):
    return subprocess.run(command, cwd=ROOT, check=True, capture_output=True, text=True).stdout


def changed_since_release(sh):
    """Has the app changed since the last release's tag? With no tag yet, yes."""
    tags = sh('git', 'tag', '--list', TAG + '*', '--sort=-v:refname').split()
    if not tags:
        return True
    return any(in_app(p) for p in sh('git', 'diff', '--name-only', tags[0], 'HEAD').splitlines())


def untested(sh):
    """Merged pull requests that changed the app and still wait for a check on real hardware (bench-check)."""
    listed = json.loads(sh('gh', 'pr', 'list', '--state', 'merged', '--label', 'bench-check', '--limit', '200',
                           '--json', 'number,files'))
    return sorted(pr['number'] for pr in listed if any(in_app(f['path']) for f in pr['files']))


def plan(api, sh, in_code, bench=True):
    """What to do now: {'release': bool, 'reason': str, and when releasing 'version' and 'build'}."""
    def wait(reason):
        return {'release': False, 'reason': reason}

    if not changed_since_release(sh):
        return wait('the app has not changed since the last release')
    held = untested(sh) if bench else []
    if held:
        return wait('bench-check is still on merged app changes: %s' % ', '.join('#%d' % n for n in held))
    app = app_id(api)
    listed = versions(api, app)
    for _, version, state in listed:
        if state in REJECTED:
            return wait('Apple rejected %s: answer it in App Store Connect first' % version)
        if state not in RELEASED | EDITABLE:
            return wait('%s is with Apple (%s): only one version can be at a time' % (version, state))
    if not any(state in RELEASED for _, _, state in listed):
        return wait('no version is on the App Store yet: the first one is sent by hand')
    version = next_version(listed, in_code)
    return {'release': True, 'version': version, 'build': next_build(api, app),
            'reason': 'releasing %s' % version}


def wait_for_build(api, app, version, build, sleep=time.sleep, tries=90):
    """The id of the uploaded build once Apple has processed it (usually 10 to 30 minutes)."""
    query = {'filter[app]': app, 'filter[preReleaseVersion.version]': version, 'filter[version]': str(build)}
    for _ in range(tries):
        found = api('GET', '/v1/builds', query)['data']
        state = found[0]['attributes']['processingState'] if found else 'not listed yet'
        if state == 'VALID':
            return found[0]['id']
        if state in ('FAILED', 'INVALID'):
            raise SystemExit('Apple could not process build %s (%s): see App Store Connect' % (build, state))
        print('build %s: %s' % (build, state), flush=True)
        sleep(30)
    raise SystemExit('build %s was not processed in time; run the workflow again' % build)


def submit(api, app, version, build_id, texts):
    """Put the build on the version, set it to release itself once approved, and send it to review."""
    listed = versions(api, app)
    started = api('GET', '/v1/reviewSubmissions', {'filter[app]': app, 'filter[platform]': 'IOS',
                                                   'filter[state]': 'READY_FOR_REVIEW'})['data']
    # An unsent submission left by a run that stopped halfway: empty it, so the version can be changed again.
    for review in started:
        for item in api('GET', '/v1/reviewSubmissions/%s/items' % review['id'])['data']:
            api('DELETE', '/v1/reviewSubmissionItems/' + item['id'])
    attributes = {'versionString': version, 'releaseType': 'AFTER_APPROVAL'}
    ident = next((i for i, _, state in listed if state in EDITABLE), None)
    if ident:
        api('PATCH', '/v1/appStoreVersions/' + ident,
            body={'data': {'type': 'appStoreVersions', 'id': ident, 'attributes': attributes}})
    else:
        ident = api('POST', '/v1/appStoreVersions', body={'data': {
            'type': 'appStoreVersions', 'attributes': dict(attributes, platform='IOS'),
            'relationships': {'app': link('apps', app)}}})['data']['id']
    api('PATCH', '/v1/appStoreVersions/%s/relationships/build' % ident, body=link('builds', build_id))
    for text in api('GET', '/v1/appStoreVersions/%s/appStoreVersionLocalizations' % ident)['data']:
        api('PATCH', '/v1/appStoreVersionLocalizations/' + text['id'], body={'data': {
            'type': 'appStoreVersionLocalizations', 'id': text['id'], 'attributes': texts}})
    if started:
        review = started[0]['id']
    else:
        review = api('POST', '/v1/reviewSubmissions', body={'data': {
            'type': 'reviewSubmissions', 'attributes': {'platform': 'IOS'},
            'relationships': {'app': link('apps', app)}}})['data']['id']
    api('POST', '/v1/reviewSubmissionItems', body={'data': {'type': 'reviewSubmissionItems', 'relationships': {
        'reviewSubmission': link('reviewSubmissions', review),
        'appStoreVersion': link('appStoreVersions', ident)}}})
    api('PATCH', '/v1/reviewSubmissions/' + review, body={'data': {
        'type': 'reviewSubmissions', 'id': review, 'attributes': {'submitted': True}}})


def release_notes(root=ROOT):
    """app/Tilt/whats-new.txt: the "What's New" text on the App Store."""
    with open(os.path.join(root, 'app/Tilt/whats-new.txt'), encoding='utf-8') as f:
        notes = f.read().strip()
    if not notes or len(notes) > 4000:
        raise SystemExit('app/Tilt/whats-new.txt must hold 1 to 4000 characters')
    return notes


def main(argv, api=call, sh=run):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    commands = parser.add_subparsers(dest='command', required=True)
    commands.add_parser('plan').add_argument('--ignore-bench-check', action='store_true')
    send = commands.add_parser('submit')
    send.add_argument('--version', required=True)
    send.add_argument('--build', required=True, type=int)
    args = parser.parse_args(argv)
    if args.command == 'plan':
        decided = plan(api, sh, code_version(), not args.ignore_bench_check)
        decided['release'] = 'true' if decided['release'] else 'false'
        for key, value in decided.items():
            print('%s=%s' % (key, value))
    else:
        # Read before the long wait, so a bad file fails at once. The listing: app/Tilt/listing/.
        texts = dict(app_listing.texts(ROOT), whatsNew=release_notes())
        app = app_id(api)
        submit(api, app, args.version, wait_for_build(api, app, args.version, args.build), texts)
        print('%s (build %d) is with Apple. It releases by itself once approved.' % (args.version, args.build))


if __name__ == '__main__':
    main(sys.argv[1:])
