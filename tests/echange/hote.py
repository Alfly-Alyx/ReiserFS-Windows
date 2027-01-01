#!/usr/bin/env python3
"""Un lecteur de cartes dont le disque change pendant des ecritures. Rien de l'ancien disque ne doit arriver sur le nouveau.
Un fichier ouvert avant est relu sans arret : jamais il ne doit montrer le nouveau disque.
Usage : hote.py DOSSIER (voir prepare.sh). Le premier tour se fait avec NTFS, comme temoin."""
import base64, os, queue, random, re, shutil, socket, struct, subprocess, sys, threading, time
W = sys.argv[1]; D = '/dev/shm/echange'; os.makedirs(D, exist_ok=True)
TAILLE, DEBUT, FICHIERS = 96 << 20, 1 << 20, 40
bons = faux = 0; debut = time.time()
def note(*m): print('%7.1f' % (time.time() - debut), *m, flush=True)
def verifie(quoi, ok, detail=''):
    global bons, faux
    if ok: bons += 1; note('  ok    ', quoi)
    else: faux += 1; note('  ECHEC ', quoi, detail)
def lance(*c): return subprocess.run(c, capture_output=True, text=True, errors='replace')

# ---- disques
def disque(nom, genre):
    """Une partition de 95 Mio. genre : reiserfs, ntfs, ou hasard (aucun systeme de fichiers)."""
    f = '%s/%s.raw' % (D, nom); n = TAILLE - DEBUT; p = D + '/partition'
    if genre == 'hasard': corps = random.randbytes(n)
    else:
        with open(p, 'wb') as g: g.truncate(n)
        r = lance('mkreiserfs', '-f', '-f', '-q', p) if genre == 'reiserfs' else lance('mkntfs', '-F', '-Q', '-q', '-s', '512', '-p', str(DEBUT // 512), '-H', '255', '-S', '63', p)
        assert r.returncode == 0, r.stderr
        corps = open(p, 'rb').read()
    tete = bytearray(DEBUT); tete[440:444] = os.urandom(4); tete[446:462] = struct.pack('<B3sB3sII', 0, b'\xfe\xff\xff', 7, b'\xfe\xff\xff', DEBUT // 512, n // 512); tete[510:512] = b'\x55\xaa'
    open(f, 'wb').write(bytes(tete) + corps); return f
def fsck(f):
    p = D + '/partition'; open(p, 'wb').write(open(f, 'rb').read()[DEBUT:]); r = subprocess.run(['reiserfsck', '--check', '--yes', p], capture_output=True, text=True, errors='replace', stdin=subprocess.DEVNULL)
    return '' if r.returncode == 0 else 'code %d ' % r.returncode + ' / '.join((r.stdout + r.stderr).strip().splitlines()[-8:])

# ---- machine
class Arret(Exception): pass
class Fige(Exception): pass     # L'image du noyau est prise : un autre travail la lit, rien de plus a apprendre ici
def moniteur(c):
    s = socket.socket(socket.AF_UNIX); s.settimeout(10); s.connect(W + '/mon'); o = b''; tours = 0
    while tours < 2:
        o = b''
        while not o.endswith(b'(qemu) '):
            d = s.recv(4096)
            if not d: raise Arret('QEMU ferme')
            o += d
        if tours == 0: s.sendall(c.encode() + b'\n')
        tours += 1
    s.close(); t = re.sub(r'\x1b\[[0-9;]*[A-Za-z]', '', o.decode(errors='replace')).replace('\r', '').split('\n', 1)[-1].replace('(qemu) ', '').strip()
    if t: note('moniteur', c, '->', t[:300])
reponses = queue.Queue(); prets = queue.Queue(); numero = 0
def ecoute():
    b = b''
    while True:
        d = serie.recv(4096)
        if not d: return
        b += d
        while b'\n' in b:
            l, b = b.split(b'\n', 1); l = l.decode(errors='replace').strip()
            m = re.search(r'PRET .*', l)
            if m: note(m[0]); prets.put(m[0]); continue
            m = re.search(r'R (\d+) ?(.*)', l)
            if m: reponses.put((int(m[1]), m[2]))
def invite(c, attente=120):
    global numero; numero += 1; serie.sendall(('%d %s\n' % (numero, base64.b64encode(c.encode()).decode())).encode()); fin = time.time() + attente
    while time.time() < fin:
        if not prets.empty(): raise Arret('Windows a redemarre')
        try: n, r = reponses.get(timeout=1)
        except queue.Empty: continue
        if n == numero: return r
    raise Arret('pas de reponse en %d s a : %s' % (attente, c[:100]))
prises = 0
def branche(f, options=''):
    global prises; prises += 1; k = 'l%d' % prises
    moniteur('drive_add 0 if=none,id=d%s,format=raw,file=%s,cache=writeback%s' % (k, f, options)); moniteur('device_add usb-storage,bus=xhci.0,id=%s,drive=d%s,removable=on,serial=ECH%s' % (k, k, k))
    r = invite('Lettre 90', 150); note('branche :', r); m = re.match(r'([A-Z]):\\ (\S+)', r)
    if not m: moniteur('device_del ' + k); raise Exception('pas de lettre : ' + r)
    return k, m[1]
def retire(k): moniteur('device_del ' + k); time.sleep(3)

# ---- un echange
def echange(i, ancien, nouveau, secondes):
    quoi = 'tour %d, %s, %s, nouveau disque : %s' % (i, ancien, 'une seconde sans disque' if secondes else 'echange instantane', nouveau); note('[%s]' % quoi)
    a = disque('ancien', ancien); n = D + '/nouveau.raw'
    if nouveau == 'reiserfs': shutil.copy(D + '/neuf.raw', n)
    else: disque('nouveau', nouveau)
    avant = open(n, 'rb').read(); k, l = branche(a)
    invite("[Charge]::Commence('%s:\\', 3); 'ok'" % l); time.sleep(4 + i % 4 * .37); note('avant :', invite('[Charge]::Ou()'))
    if secondes: moniteur('eject -f d' + k); time.sleep(secondes)
    moniteur('change d%s %s raw' % (k, n)); time.sleep(6)
    r = invite('[Charge]::Finit()', 240); note('apres :', r); verifie(quoi + ' : aucun programme fige', r.endswith('bloques : 0'), r)
    if not r.endswith('bloques : 0'):
        if not os.path.exists(W + '/image'):
            # Windows fige ne repond plus : une interruption non masquable lui fait ecrire sa memoire, puis redemarrer
            moniteur('nmi'); prets.get(timeout=1500); time.sleep(60)
            note('image du noyau :', invite("$f = Get-Item C:\\Windows\\MEMORY.DMP; $f.Length; $f.LastWriteTime; fsutil volume flush C:", 120)); open(W + '/image', 'w').close(); raise Fige()
        raise Arret('pas de reponse des programmes')
    f = re.search(r'fausses : (\d+)', r)[1]
    # A l'instant d'un echange que personne ne peut faire, une lecture deja partie trouve l'autre disque, chez NTFS aussi
    if ancien == 'reiserfs' and secondes: verifie(quoi + ' : aucune lecture de l\'autre disque', f == '0', f)
    if nouveau == 'reiserfs':
        # Les programmes de l'essai ecrivent peut-etre encore par son nom : c'est permis, ce sont de nouveaux fichiers. Les siens doivent rester
        r = invite('Lettre 60', 120); note('nouveau disque :', r); m = re.match(r'([A-Z]):\\ ', r); verifie(quoi + ' : vu par Windows', bool(m), r)
        if m: r = invite("[Charge]::Relit('%s:\\', %d)" % (m[1], FICHIERS), 200); verifie(quoi + ' : ses fichiers', r == 'ok', r); note('demontage :', invite("[Charge]::Demonte('%s:')" % m[1]))
    retire(k); apres = open(n, 'rb').read(); change = [s for s in range(0, len(avant), 512) if avant[s:s + 512] != apres[s:s + 512]]; vieux = open(a, 'rb').read()
    note('secteurs changes sur le nouveau disque : %d, les premiers : %s ; comme sur l\'ancien : %d' % (len(change), [s // 512 for s in change[:12]], sum(apres[s:s + 512] == vieux[s:s + 512] for s in change)))
    if nouveau == 'reiserfs':
        r = fsck(n); verifie(quoi + ' : reiserfsck du nouveau', r == '', r)
    elif not secondes: note('limite connue,', ancien, ': secteurs ecrits sur le nouveau disque par un echange instantane :', len(change))
    else: verifie(quoi + ' : rien d\'ecrit sur le nouveau', not change, '%d secteurs, dont %d de fichiers' % (len(change), sum(b'ANCIEN' in apres[s:s + 512] for s in change)))
    if ancien == 'reiserfs': r = fsck(a); verifie(quoi + ' : reiserfsck de l\'ancien', r == '', r)

# ---- un refus qui ne dure pas
# Windows essaie huit fois chaque ecriture refusee, environ une seconde en tout.
# Un disque sans place est retire par Windows, avec tout ce qui attendait. Celui-ci rend une erreur d'ecriture, comme un cable qui lache
class Disque:
    """Un disque tenu par ce programme (protocole NBD). Apres `bon`, il refuse le contenu des fichiers, mais pas les noeuds de l'arbre."""
    def __init__(self, f):
        self.d = bytearray(open(f, 'rb').read()); self.bon = None; self.hasard = False; self.refuses = 0; self.nom = D + '/nbd'
        if os.path.exists(self.nom): os.unlink(self.nom)
        self.s = socket.socket(socket.AF_UNIX); self.s.bind(self.nom); self.s.listen(2); threading.Thread(target=self.sert, daemon=True).start()
    def sert(self):
        while True:
            c, _ = self.s.accept()
            try: self.parle(c)
            except (EOFError, OSError, struct.error): pass
            c.close()
    def parle(self, c):
        def lit(n):
            b = b''
            while len(b) < n:
                x = c.recv(n - len(b))
                if not x: raise EOFError
                b += x
            return b
        c.sendall(b'NBDMAGICIHAVEOPT' + struct.pack('>H', 1)); lit(4); drapeaux = 1 | 4       # Drapeaux presents, vidage
        while True:
            _, o, n = struct.unpack('>8sII', lit(16)); lit(n)
            rep = lambda t, b=b'': c.sendall(struct.pack('>QIII', 0x3e889045565a9, o, t, len(b)) + b)
            if o == 1: c.sendall(struct.pack('>QH', len(self.d), drapeaux) + bytes(124)); break
            if o in (6, 7):
                rep(3, struct.pack('>HQH', 0, len(self.d), drapeaux)); rep(1)
                if o == 7: break
            elif o == 2: rep(1); return
            else: rep(0x80000001)
        while True:
            _, _, t, h, p, n = struct.unpack('>IHH8sQI', lit(28)); e, b = 0, b''
            if t == 0: b = bytes(self.d[p:p + n])
            elif t == 1:
                x = lit(n)
                # Niveau, nombre d'elements. Avec NTFS, seul le contenu de l'essai ressemble au hasard
                noeud = len(set(x[:512])) < 150 if self.hasard else 1 <= x[0] <= 5 and x[1] == 0 and x[3] < 2
                if self.bon is not None and p + n > self.bon and not noeud: e = 5; self.refuses += 1
                else: self.d[p:p + n] = x
            elif t == 2: return
            c.sendall(struct.pack('>II8s', 0x67446698, e, h) + b)
CLE = "'HKLM:\\SYSTEM\\CurrentControlSet\\Services\\rfsd\\Parameters'"
def annonces():
    """Ce que Windows a dit depuis le debut du cas : les pertes (50), la fenetre (26), les erreurs de disque."""
    return invite("$e = @(Get-WinEvent -FilterHashtable @{ LogName = 'System'; StartTime = $depuis } -EA SilentlyContinue | ? { $_.Id -in 50, 26, 140, 57, 137, 7, 51, 153, 157 }); ($e | group ProviderName, Id | % { $_.Name + ' x' + $_.Count }) -join ' ; '; ' | '; ($e | ? { $_.Id -in 50, 26 } | select -First 2 | % { $_.Message }) -join ' / '", 120)
def refus(quoi, N, M, genre='reiserfs', duree=0):
    """Le disque prend le journal et les noms, pas le contenu des fichiers, puis il accepte tout de nouveau. Rien ne doit manquer.
    duree : secondes de refus ajoutees, plus que la patience du driver (60). Il doit alors dire la perte et ne plus rien ecrire.
    NTFS est un temoin : ce qu'il fait est note, pas verifie."""
    note('[%s]' % quoi); x = Disque(disque('ancien', genre)); x.hasard = genre == 'ntfs'; notre = genre == 'reiserfs'; juge = verifie if notre else lambda q, ok, d='': note('  temoin', q, 'oui' if ok else 'NON', d)
    invite("$depuis = Get-Date; $null = New-ItemProperty %s SyncOnClose -PropertyType DWord -Value 0 -Force; 'ok'" % CLE)
    k, l = branche('nbd+unix:///?socket=' + x.nom, ',werror=report'); x.bon = DEBUT + (36 << 20) if notre else 0
    P = "'%s:\\', %d, %d)" % (l, N, M)
    try:
        t = time.time(); r = invite('[Charge]::Promet(' + P, 400 if notre else 900); note('pendant le refus :', r, ';', x.refuses, 'ecritures refusees par le disque, en %d s' % (time.time() - t)); verifie(quoi + ' : le disque a refuse', x.refuses > 0)
        m = re.search(r', fausses (\d+), verrou (.*)', r); juge(quoi + ' : aucune lecture fausse', bool(m) and m[1] == '0', r)
        if duree:
            time.sleep(duree); r = annonces(); note('annonces :', r); juge(quoi + ' : la perte est dite', 'rfsd 50' in r or 'rfsd, 50' in r, r)
            r = invite("try { [IO.File]::WriteAllText('%s:\\apres', 'x'); 'ecrit' } catch { 'refuse ' + $_.Exception.InnerException.Message }" % l); juge(quoi + ' : plus rien n\'est ecrit ensuite', r.startswith('refuse'), r); x.bon = None
        else:
            juge(quoi + ' : volume pas verrouille', bool(m) and m[2].startswith('refuse'), r); x.bon = None
            note('puis :', invite('[Charge]::Vide(' + P, 300)[:600])
            r = invite('[Charge]::Relit(' + P, 200); juge(quoi + ' : fichiers tout de suite', r.startswith('ok'), r); note('annonces :', annonces())
    finally: x.bon = None
    note('demontage :', invite("[Charge]::Demonte('%s:')" % l)); retire(k); open(D + '/apres.raw', 'wb').write(x.d)
    if notre: r = fsck(D + '/apres.raw'); verifie(quoi + ' : reiserfsck', r == '', r)
    k, l = branche(D + '/apres.raw'); r = invite("[Charge]::Relit('%s:\\', %d, %d)" % (l, N, M), 200)
    if duree: note('apres un nouveau branchement :', r)
    else: juge(quoi + ' : fichiers apres un nouveau branchement', r.startswith('ok'), r)
    invite("[Charge]::Demonte('%s:')" % l); retire(k); invite("Remove-ItemProperty %s SyncOnClose; 'ok'" % CLE)

c = ['qemu-system-x86_64', '-enable-kvm', '-machine', 'pc', '-cpu', 'host', '-smp', '4', '-m', '6G', '-drive', 'if=ide,index=0,format=raw,file=%s/win.raw,cache=unsafe' % W, '-device', 'qemu-xhci,id=xhci', '-nic', 'none', '-vga', 'std', '-display', 'none',
     '-chardev', 'socket,id=ser,path=%s/ser,server=on,wait=off' % W, '-serial', 'chardev:ser', '-monitor', 'unix:%s/mon,server,nowait' % W, '-rtc', 'base=localtime']
if os.path.exists(W + '/vars.fd'): c += ['-drive', 'if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd', '-drive', 'if=pflash,format=raw,file=%s/vars.fd' % W]
q = subprocess.Popen(c); time.sleep(3); assert q.poll() is None
serie = socket.socket(socket.AF_UNIX); serie.connect(W + '/ser'); threading.Thread(target=ecoute, daemon=True).start()
try:
    prets.get(timeout=2400); time.sleep(20)
    while not prets.empty(): prets.get()
    shutil.move(disque('neuf0', 'reiserfs'), D + '/neuf.raw'); k, l = branche(D + '/neuf.raw')
    r = invite("[Charge]::Remplit('%s:\\', %d)" % (l, FICHIERS)); verifie('disque neuf rempli', r == 'ok', r); r = invite("[Charge]::Demonte('%s:')" % l); verifie('disque neuf demonte', r == 'ok', r); retire(k); r = fsck(D + '/neuf.raw'); verifie('disque neuf, reiserfsck', r == '', r)
    # Le retrait refuse des pages, l'ecriture suivante vide le cache, et Windows ferme alors un ancien objet : voir RfsdQueueCloseRequest.
    # La seconde sans disque d'abord : aucune personne ne fait plus vite. L'echange instantane n'existe que dans QEMU.
    def cas(*liste):
        for a in liste:
            try: refus(*a)      # Gros : ecrits sans attendre le journal. Petits : leur contenu attend avec lui
            except Arret: raise
            except Exception as e:
                (verifie(a[0], False, '%s %s' % (type(e).__name__, e)) if 'NTFS' not in a[0] else note(a[0], ': pas fini', e)); moniteur('device_del l%d' % prises); time.sleep(5)
    cas(('refus passager, gros fichiers', 8, 1000), ('refus passager, petits fichiers', 30, 0), ('refus qui dure', 30, 0, 'reiserfs', 75))
    plan = [('ntfs', 'hasard', 1), ('reiserfs', 'hasard', 1), ('reiserfs', 'reiserfs', 1), ('reiserfs', 'reiserfs', 0)]
    for i, t in enumerate(plan, 1):
        if time.time() - debut > 3600: note('plus le temps'); break
        try: echange(i, *t)
        except Fige: break
        except Arret as e:
            verifie('tour %d' % i, False, str(e)); moniteur('device_del l%d' % prises); moniteur('system_reset') if 'reponse' in str(e) else None
            try: prets.get(timeout=900)
            except queue.Empty: raise Arret('Windows ne revient pas')
            time.sleep(20)
            while not prets.empty(): prets.get()
        except Exception as e: verifie('tour %d' % i, False, '%s %s' % (type(e).__name__, e))
    # Le temoin en dernier : il peut faire attendre le programme tres longtemps
    try: cas(('temoin NTFS, petits fichiers', 30, 0, 'ntfs'), ('temoin NTFS, gros fichiers', 3, 1000, 'ntfs'))
    except Arret as e: note('temoin NTFS : pas fini,', e)
except (Arret, queue.Empty) as e: verifie('la machine d\'essai', False, repr(e))
q.kill(); note('FIN : %d reussis, %d en echec' % (bons, faux)); sys.exit(faux != 0)
