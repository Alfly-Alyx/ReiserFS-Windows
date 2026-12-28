"""Essaie mkreiserfs et reiserfsck sur des images, jamais sur un disque.
Usage : python -I test_outils.py DOSSIER_DES_OUTILS DOSSIER_DE_TRAVAIL [IMAGE_REISERFS]
Chaque resultat est relu par lire_image.py, qui ne partage aucun code avec les outils."""
import ctypes, os, random, re, shutil, struct, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from marques import anciens_raid, marques

tools, work = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
real = os.path.abspath(sys.argv[3]) if len(sys.argv) > 3 else None
here = os.path.dirname(os.path.abspath(__file__))
failed = []
os.makedirs(work, exist_ok=True)
os.chdir(work)

def run(tool, *args, answer='Yes\n'):
    p = subprocess.run([os.path.join(tools, tool + '.exe'), *args], input=answer.encode(), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
    text = p.stdout.decode('utf-8', 'replace')
    open('journal.txt', 'a', encoding='utf-8').write('\n### %s %s -> %d\n%s\n' % (tool, ' '.join(args), p.returncode, re.sub(r'.\x08', '', text)[-6000:]))
    return p.returncode, text

def check(name, ok, detail=''):
    print('  %s %s %s' % ('ok   ' if ok else 'ECHEC', name, detail if not ok else ''))
    if not ok:
        failed.append(name)

def listing(image):
    shutil.rmtree('lu', ignore_errors=True)
    p = subprocess.run([sys.executable, '-I', os.path.join(here, 'lire_image.py'), image, 'lu'], capture_output=True, text=True)
    path = 'lu/SHA256.txt'
    return (sorted(open(path, encoding='utf-8').read().split('\n')) if os.path.exists(path) else None), p.stderr[-300:]

def blank(name, size, fill=0):
    with open(name, 'wb') as f:
        if fill:
            block = bytes([fill]) * (1 << 20)
            for _ in range(size >> 20):
                f.write(block)
        else:
            f.truncate(size)

open('journal.txt', 'w').close()
print('[formatage]')
for size, fill in ((40 << 20, 0), (200 << 20, 0xA5), (5 << 30, 0)):
    blank('neuf.img', size, fill)
    code, _ = run('mkreiserfs', '-f', '-f', '-q', '-l', 'essai', 'neuf.img')
    check('formater %d Mio' % (size >> 20), code == 0, 'code %d' % code)
    code, text = run('reiserfsck', '--check', 'neuf.img')
    check('reiserfsck --check', code == 0 and 'No corruptions found' in text, 'code %d' % code)
    with open('neuf.img', 'rb') as f:
        f.seek(65536)
        sb = f.read(204)
    check('superbloc', sb[52:61] == b'ReIsEr2Fs' and struct.unpack_from('<I', sb)[0] == size // 4096 and sb[100:105] == b'essai' and any(sb[84:100]))
    check('racine vide lisible', set(listing('neuf.img')[0] or 'x') == {''}, str(listing('neuf.img')))
os.remove('neuf.img')
blank('petit.img', 8 << 20)
code, _ = run('mkreiserfs', '-f', '-f', 'petit.img')
check('volume trop petit refuse', code != 0)
os.remove('petit.img')
blank('non.img', 40 << 20)
code, _ = run('mkreiserfs', 'non.img', answer='n\n')
check('sans confirmation, rien n est ecrit', code != 0 and not any(open('non.img', 'rb').read()))
os.remove('non.img')

print('[disques donnes a autre chose]')
blank('autre.img', 40 << 20)
run('mkreiserfs', '-f', '-f', 'autre.img')
good = open('autre.img', 'rb').read()
for name, offset, mark in marques(len(good)):
    data = good[:offset] + mark + good[offset + len(mark):]
    open('autre.img', 'wb').write(data)
    codes = [run('reiserfsck', mode, '--yes', 'autre.img')[0] for mode in ('--check', '--fix-fixable', '--rebuild-sb', '--rebuild-tree')]
    check(name + ' : reiserfsck refuse, image identique', codes == [8] * 4 and open('autre.img', 'rb').read() == data, str(codes))
    code, _ = run('mkreiserfs', '-f', '-f', 'autre.img')
    check(name + ' : formater expres reste possible', code == 0 and run('reiserfsck', '--check', '--yes', 'autre.img')[0] == 0)
date = int.from_bytes(good[65536 + 120:65536 + 124], 'little')
taille = int.from_bytes(good[65536:65536 + 4], 'little') * 4096
check('le ReiserFS couvre tout le volume, et est date', taille == len(good) and date > 1700000000, '%d %d %d' % (taille, len(good), date))
for name, offset, mark, refused in anciens_raid(len(good), date):
    open('autre.img', 'wb').write(good[:offset] + mark + good[offset + len(mark):])
    code, _ = run('reiserfsck', '--check', '--yes', 'autre.img')
    check('ancien RAID ' + name + (' : refuse' if refused else ' : accepte'), code == (8 if refused else 0), str(code))
    # Le ReiserFS d'un miroir s'arrete avant la marque, celui de plusieurs disques depasse le volume
    for cas, blocs in (('miroir', offset // 4096), ('agregat', len(good) // 4096 * 2 - 64)):
        petit = bytearray(good)
        petit[65536:65536 + 4] = blocs.to_bytes(4, 'little')
        petit[offset:offset + len(mark)] = mark
        open('autre.img', 'wb').write(petit)
        code, _ = run('reiserfsck', '--check', '--yes', 'autre.img')
        check('ancien RAID %s, %s : refuse' % (name, cas), code == 8, str(code))
os.remove('autre.img')

def pending(image):
    """Imite un arrachage : la racine n'est plus bonne que dans le journal, pas encore recopiee en place."""
    with open(image, 'r+b') as f:
        f.seek(65536)
        sb = f.read(204)
        root, start, _, size = struct.unpack_from('<4I', sb, 8)
        def block(n, data=None):
            f.seek(n * 4096)
            return f.write(data) if data else f.read(4096)
        header = bytearray(block(start + size))
        last, offset, mount = struct.unpack_from('<3I', header)
        trans = last + 1
        desc = bytearray(4096)
        struct.pack_into('<4I', desc, 0, trans, 1, mount, root)
        desc[-12:-4] = b'ReIsErLB'
        good = block(root)
        for i, data in enumerate((bytes(desc), good, struct.pack('<2I', trans, 1).ljust(4096, b'\0'))):
            block(start + (offset + i) % size, data)
        block(root, random.Random(2).randbytes(4096))

print('[longues listes de blocs reserves]')
# Une cle USB BitLocker en reserve plus de 1300 : trop pour une seule feuille de l'arbre
def marked(image, blocks):
    with open(image, 'rb') as f:
        n = 0
        for b in blocks:
            f.seek((b // 32768 * 32768 or 17) * 4096 + b % 32768 // 8)
            n += f.read(1)[0] >> b % 8 & 1
        return n
for blocks in ([*range(16368, 17702), *range(24560, 24576), *range(32752, 32768)], [*range(20000, 32000)]):
    open('blocs.txt', 'w').write('\n'.join(map(str, blocks)) + '\n')
    for name, before in (('mkreiserfs', None), ('--fix-fixable', '--fix-fixable'), ('--rebuild-tree', '--rebuild-tree')):
        blank('blocs.img', 256 << 20)
        code = run('mkreiserfs', '-f', '-f', '-q', *([] if before else ['-B', 'blocs.txt']), 'blocs.img')[0]
        if before:
            code = run('reiserfsck', before, '--quiet', *(['--yes'] if before == '--fix-fixable' else []), '-B', 'blocs.txt', 'blocs.img')[0]
        check('%d blocs, %s' % (len(blocks), name), code in (0, 1) and marked('blocs.img', blocks) == len(blocks), 'code %d, %d marques' % (code, marked('blocs.img', blocks)))
        check('%d blocs, %s : --check' % (len(blocks), name), run('reiserfsck', '--check', 'blocs.img')[0] == 0)
for n in ('blocs.img', 'blocs.txt'):
    os.remove(n)

print('[cibles refusees]')
# Une lettre libre, et aucune autre : ces essais ne doivent jamais viser un vrai volume.
used = ctypes.windll.kernel32.GetLogicalDrives()
free = next(chr(65 + i) for i in range(25, 2, -1) if not used >> i & 1)
for name in ('\\\\.\\' + free + ':', '\\\\?\\' + free + ':', '//./' + free + ':', free + ':', free + ':\\', '\\??\\' + free + ':',
             r'\\.\PhysicalDrive99', r'\\?\PhysicalDrive99', r'\Device\Harddisk99\DR99', r'\\.\C:\pagefile.sys', 'nul', '.'):
    check('mkreiserfs ' + name, run('mkreiserfs', '-f', '-f', name)[0] != 0)
    check('reiserfsck ' + name, run('reiserfsck', '--check', name)[0] != 0)

if real:
    print('[vraie image]')
    before, _ = listing(real)
    shutil.copyfile(real, 'copie.img')
    code, text = run('reiserfsck', '--check', 'copie.img')
    check('--check', code == 0 and 'No corruptions found' in text, 'code %d' % code)
    same = lambda a, b: open(a, 'rb').read() == open(b, 'rb').read()
    check('--check n ecrit rien', same('copie.img', real))
    pending('copie.img')
    shutil.copyfile('copie.img', 'avant.img')
    code, text = run('reiserfsck', '--check', '--yes', 'copie.img')
    check('journal en attente : --check sans erreur', code == 0 and 'No corruptions found' in text, 'code %d' % code)
    check('journal en attente : --check n ecrit rien', same('copie.img', 'avant.img'))
    code, _ = run('reiserfsck', '--fix-fixable', '--yes', 'copie.img')
    check('journal en attente : --fix-fixable', code in (0, 1), 'code %d' % code)
    check('journal en attente : tous les fichiers retrouves', listing('copie.img')[0] == before)
    os.remove('avant.img')
    code, text = run('reiserfsck', '--rebuild-tree', '-S', 'copie.img')
    check('--rebuild-tree sur un volume sain', code in (0, 1), 'code %d' % code)
    check('aucun fichier perdu', listing('copie.img')[0] == before)
    code, text = run('reiserfsck', '--check', 'copie.img')
    check('--check apres reconstruction', code == 0, 'code %d' % code)

    # Partition reduite par un autre outil : rien ne doit etre ecrit, meme avec un journal en attente. Agrandie : comme avant.
    for waiting in (False, True):
        for change in (-4096, -20 << 20, 64 << 20):
            for mode in (['--check', '--yes'], ['--fix-fixable', '--yes'], ['--rebuild-tree'], ['--rebuild-tree', '-S'], ['--clean-attributes', '--yes']):
                shutil.copyfile(real, 'copie.img')
                if waiting:
                    pending('copie.img')
                os.truncate('copie.img', os.path.getsize(real) + change)
                shutil.copyfile('copie.img', 'avant.img')
                code, text = run('reiserfsck', *mode, 'copie.img')
                name = 'partition %+d Kio, %s%s' % (change >> 10, mode[0], ', journal en attente' if waiting else '')
                if change < 0:
                    check(name + ' : refuse, rien d ecrit', code not in (0, 1) and same('copie.img', 'avant.img') and 'not big enough' in text, 'code %d %s' % (code, text[-200:]))
                else:
                    check(name, code in (0, 1) and open('copie.img', 'rb').read(65540)[65536:] == open(real, 'rb').read(65540)[65536:] and (waiting and mode[0] == '--check' or listing('copie.img')[0] == before), 'code %d' % code)
    os.remove('avant.img')

    # Racine de l'arbre detruite : le volume est illisible, la reconstruction doit tout retrouver.
    shutil.copyfile(real, 'copie.img')
    with open('copie.img', 'r+b') as f:
        f.seek(65536 + 8)
        root = struct.unpack('<I', f.read(4))[0]
        f.seek(root * 4096)
        f.write(random.Random(1).randbytes(4096))
    code, _ = run('reiserfsck', '--check', 'copie.img')
    check('racine detruite : detectee', code not in (0, 1), 'code %d' % code)
    code, _ = run('reiserfsck', '--fix-fixable', '--yes', 'copie.img')
    check('racine detruite : --fix-fixable renonce', code not in (0, 1), 'code %d' % code)
    code, _ = run('reiserfsck', '--rebuild-tree', 'copie.img')
    check('racine detruite : reconstruite', code in (0, 1), 'code %d' % code)
    check('racine detruite : tous les fichiers retrouves', listing('copie.img')[0] == before)
    check('racine detruite : --check', run('reiserfsck', '--check', 'copie.img')[0] == 0)

    # Annulation : l'image doit redevenir identique octet pour octet.
    shutil.copyfile(real, 'copie.img')
    code, _ = run('reiserfsck', '--rebuild-tree', '-R', 'annuler.bin', 'copie.img')
    changed = open('copie.img', 'rb').read() != open(real, 'rb').read()
    code2, _ = run('reiserfsck', '--rollback-fsck-changes', '-R', 'annuler.bin', 'copie.img')
    check('annulation de la reparation', changed and open('copie.img', 'rb').read() == open(real, 'rb').read(), 'codes %d %d, image modifiee : %s' % (code, code2, changed))
    for n in ('copie.img', 'annuler.bin'):
        if os.path.exists(n):
            os.remove(n)

print('ECHEC : ' + ', '.join(failed) if failed else 'Tous les tests passent.')
sys.exit(bool(failed))
