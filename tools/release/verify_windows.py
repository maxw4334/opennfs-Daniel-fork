"""Run python tools/release/verify_windows.py OpenNFS-test.zip before shipping."""
import hashlib
import json
import sys
from zipfile import ZipFile

def verify_exe(data):
    if data[:2] != b'MZ':
        raise ValueError('Invalid Windows executable')
    for marker in (b'PS1 engine bank ', b'Started PS1 race music ', b'PC track filter v1'):
        if marker not in data:
            raise ValueError(f'Stale executable, missing {marker!r}. Clean rebuild required.')
    return hashlib.sha256(data).hexdigest()

def verify_zip(path):
    with ZipFile(path) as archive:
        names = [item.filename for item in archive.infolist()
                 if item.filename.lower().split('/')[-1] == 'opennfs.exe']
        if len(names) != 1 or not names[0].lower().endswith('bin/opennfs.exe'):
            raise ValueError('Expected one bin/OpenNFS.exe')
        root = names[0][:-len('bin/OpenNFS.exe')]
        digest = verify_exe(archive.read(names[0]))
        for theme in ('', 'classic/'):
            layout = json.loads(archive.read(root+'resources/ui/menu/layout/'+theme+'settings.json'))
            if not any(e.get('id') == 'graphics' and e.get('tabOrder') == 0
                       and e.get('onClick') == 'onGraphics' for e in layout['elements']):
                raise ValueError('Stale Graphics layout: '+theme+'settings.json')
        return digest

if __name__ == '__main__':
    print('Verified Windows package. OpenNFS.exe SHA256', verify_zip(sys.argv[1]))
