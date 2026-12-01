#!/usr/bin/env python3
"""Finds the mbedtls for the firmware's Mac tests and writes the compiler arguments for it.

  tools/host_mbedtls.py <out dir>
Writes <out dir>/mbedtls.args (one argument per line, for `c++ ... @<out dir>/mbedtls.args`). ESP-IDF's own copy first
($IDF_PATH or ~/esp/esp-idf, components/mbedtls/mbedtls: the exact code on the chip), compiled into the out dir with
firmware/tilt_hub/test/mbedtls_host.h; else a system mbedtls 3 (Homebrew's, then the usual prefixes), as the firmware
calls it the mbedtls 3 way. A system mbedtls 2 is refused; none at all exits 1 with the line to install it.
tools/firmware_tests.sh calls it.
"""
import os
import re
import shutil
import subprocess
import sys

INSTALL = ('hub test: no mbedtls. Install it (Mac: brew install mbedtls; Linux: apt-get install libmbedtls-dev) '
           'or ESP-IDF.')
HOST_HEADER_DIR = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', 'firmware', 'tilt_hub', 'test'))
# The parts of mbedtls the tests use: signatures, the key exchange and the AES-GCM seal (aesce: Arm, aesni: x86).
SOURCES = ('sha256 ecdsa ecp ecp_curves bignum bignum_core constant_time platform_util platform asn1parse asn1write '
           'md hmac_drbg sha1 sha512 sha3 md5 ripemd160 ecdh hkdf base64 gcm aes aesce aesni cipher cipher_wrap').split()
CONFIG = '-DMBEDTLS_USER_CONFIG_FILE="mbedtls_host.h"'


def idf_mbedtls(env, home):
    """ESP-IDF's mbedtls folder, or None."""
    idf = env.get('IDF_PATH') or os.path.join(home, 'esp', 'esp-idf')
    mbed = os.path.join(idf, 'components', 'mbedtls', 'mbedtls')
    return mbed if os.path.isfile(os.path.join(mbed, 'library', 'ecdsa.c')) else None


def idf_args(mbed, out_dir, cc):
    """Compiles ESP-IDF's copy into out_dir and gives the arguments for it."""
    flags = ['-I' + os.path.join(mbed, 'include'), CONFIG, '-I' + HOST_HEADER_DIR]
    objs = []
    for name in SOURCES:
        obj = os.path.join(out_dir, 'mbed_%s.o' % name)
        subprocess.run([cc, '-O1'] + flags + ['-c', os.path.join(mbed, 'library', name + '.c'), '-o', obj], check=True)
        objs.append(obj)
    return flags + objs


def system_prefixes():
    """Where a system mbedtls may be: Homebrew's (if brew is there), then the usual prefixes."""
    out = []
    if shutil.which('brew'):
        r = subprocess.run(['brew', '--prefix', 'mbedtls'], capture_output=True, text=True)
        if r.returncode == 0 and r.stdout.strip():
            out.append(r.stdout.strip())
    return out + ['/opt/homebrew', '/usr/local', '/usr']


def version(prefix):
    """(major, version text) of the mbedtls under prefix, or None. mbedtls 3 has build_info.h; 2 only version.h."""
    inc = os.path.join(prefix, 'include', 'mbedtls')
    for name in ('build_info.h', 'version.h'):
        path = os.path.join(inc, name)
        if os.path.isfile(path):
            with open(path) as f:
                text = f.read()
            major = re.search(r'#define\s+MBEDTLS_VERSION_MAJOR\s+(\d+)', text)
            string = re.search(r'#define\s+MBEDTLS_VERSION_STRING\s+"([^"]*)"', text)
            if major:
                return int(major.group(1)), string.group(1) if string else major.group(1)
    return None


def prefix_args(prefix):
    """The arguments for the mbedtls under prefix (/usr is already where the compiler looks)."""
    if prefix == '/usr':
        return ['-lmbedcrypto']
    return ['-I' + os.path.join(prefix, 'include'), '-L' + os.path.join(prefix, 'lib'), '-lmbedcrypto']


def find(out_dir, env=None, home=None, prefixes=None, cc='cc'):
    """(compiler arguments, None) for mbedtls, or (None, the line that says why not)."""
    env = os.environ if env is None else env
    home = os.path.expanduser('~') if home is None else home
    mbed = idf_mbedtls(env, home)
    if mbed:
        return idf_args(mbed, out_dir, cc), None
    old = None
    for p in system_prefixes() if prefixes is None else prefixes:
        v = version(p)
        if v and v[0] == 3:
            return prefix_args(p), None
        if v and old is None:
            old = ('hub test: found mbedtls %s in %s, but the firmware needs mbedtls 3 '
                   '(ESP-IDF, or a system mbedtls 3: brew install mbedtls; apt-get install libmbedtls-dev)') % (v[1], p)
    return None, old or INSTALL


def main(argv=None, **kw):
    argv = sys.argv[1:] if argv is None else argv
    if len(argv) != 1:
        print('usage: host_mbedtls.py <out dir>', file=sys.stderr)
        return 2
    args, why = find(argv[0], **kw)
    if args is None:
        print(why, file=sys.stderr)
        return 1
    with open(os.path.join(argv[0], 'mbedtls.args'), 'w') as f:
        f.write(''.join('"%s"\n' % a.replace('\\', '\\\\').replace('"', '\\"') for a in args))
    return 0


if __name__ == '__main__':
    sys.exit(main())
