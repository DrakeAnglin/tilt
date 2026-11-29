"""The App Store listing text, one file per App Store field in app/Tilt/listing/ (issue #307).

texts(root) reads and checks it, and gives it back under Apple's field names, ready to send with a new version.
"""
import os

# Words the listing must not use, and where the right word comes from.
OLD_WORDS = [
    ('a User', 'CONTEXT.md: the role is Guest (with Owner); avoid "user"'),
    ('Follow sunrise', 'ADR 0007: sun-time automations are made in Apple Home or Alexa'),
    ('directly', 'ADR 0003: the app talks to the Tilt Hub, the hub to the controllers'),
    ('angle', 'CONTEXT.md: tilt is the word a person sees; Angle is the raw sensor reading'),
]

# Apple's field name, its file, and Apple's limit in characters.
FIELDS = [
    ('description', 'description.txt', 4000),
    ('promotionalText', 'promotional-text.txt', 170),
    ('keywords', 'keywords.txt', 100),
]


def texts(root):
    out = {}
    for key, name, limit in FIELDS:
        path = os.path.join(root, 'app', 'Tilt', 'listing', name)
        if not os.path.isfile(path):
            raise SystemExit(f'app listing: {name} is missing ({path})')
        with open(path, encoding='utf-8') as f:
            text = f.read().strip()
        if not text:
            raise SystemExit(f'app listing: {name} is empty')
        if len(text) > limit:
            raise SystemExit(f'app listing: {name} is {len(text)} characters, Apple allows {limit}')
        for word, why in OLD_WORDS:
            if word.lower() in text.lower():
                raise SystemExit(f'app listing: {name} says "{word}" ({why})')
        out[key] = text
    return out
