"""Упаковка self-contained glTF автора в GLB. Запуск: python3 scripts/characters.py КАТАЛОГ_GLTF."""
import base64
import json
from pathlib import Path
import struct
import sys

names = ['Casual_Male', 'Casual_Female', 'Doctor_Male_Old', 'Doctor_Female_Young',
         'Worker_Male', 'Worker_Female', 'Suit_Male', 'Suit_Female']
clips = ['Idle', 'Walk', 'Run', 'SitDown', 'RecieveHit']
output = Path(__file__).resolve().parents[1] / 'web/public/characters'
output.mkdir(exist_ok=True)
manifest = []
for name in names:
    model = json.loads((Path(sys.argv[1]) / (name + '.gltf')).read_text())
    model['animations'] = [a for a in model['animations'] if a['name'] in clips]
    assert set(clips) == {a['name'] for a in model['animations']}
    for anim in model['animations']:
        anim['channels'] = [channel for channel in anim['channels'] if not (
            channel['target']['path'] == 'translation' and
            model['nodes'][channel['target']['node']]['name'] in ('Bone', 'CharacterArmature'))]
    binary = base64.b64decode(model['buffers'][0].pop('uri').split(',', 1)[1])
    raw = json.dumps(model, separators=(',', ':')).encode()
    raw += b' ' * (-len(raw) % 4)
    binary += bytes(-len(binary) % 4)
    glb = (struct.pack('<4sII', b'glTF', 2, 28 + len(raw) + len(binary))
           + struct.pack('<I4s', len(raw), b'JSON') + raw
           + struct.pack('<I4s', len(binary), b'BIN\0') + binary)
    (output / (name + '.glb')).write_bytes(glb)
    manifest.append(dict(file=name + '.glb', clips=clips, rig=model['skins'][0].get('name')))
(output / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
