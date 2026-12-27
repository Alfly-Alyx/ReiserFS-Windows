"""Lecteur ReiserFS independant du pilote : liste une image et prepare les cas de test."""
import struct,sys,os,collections,hashlib
img=open(sys.argv[1],'rb').read(); out=sys.argv[2]; BS=4096
root=struct.unpack_from('<I',img,65536+8)[0]
items=[]; st=collections.Counter()
def key(b,ver=None):
    d,o,q=struct.unpack('<IIQ',b); t=q>>60
    if t in(0,15):
        off,u=q&0xffffffff,q>>32; return d,o,off,{0:0,0xfffffffe:1,0xffffffff:2,500:3}.get(u,u),1
    return d,o,q&((1<<60)-1),t,2
def walk(n):
    b=img[n*BS:(n+1)*BS]; lvl,cnt=struct.unpack_from('<HH',b)
    st['blocs niveau %d'%lvl]+=1
    if lvl==1:
        for i in range(cnt):
            k,x,ln,loc,v=struct.unpack_from('<16sHHHH',b,24+24*i); kk=key(k); st['item type %s cle v%d'%(kk[3],kk[4] if kk[3] else 0)]+=1
            items.append((kk[:4],x,b[loc:loc+ln],v))
    else:
        for i in range(cnt+1): walk(struct.unpack_from('<I',b,24+16*cnt+8*i)[0])
walk(root)
objs=collections.defaultdict(lambda:dict(stat=None,parts=[],dir=[]))
for (d,o,off,t),x,data,v in items:
    r=objs[(d,o)]
    if t==0: r['stat']=data
    elif t in(1,2): r['parts'].append((off-1,t,data))
    elif t==3:
        prev=len(data)
        for i in range(x):
            ho,hd,hj,hl,hs=struct.unpack_from('<IIIHH',data,16*i)
            r['dir'].append((data[hl:prev].split(b'\0')[0].decode('utf-8','replace'),hd,hj)); prev=hl
def content(r,size):
    c=bytearray(size)
    for off,t,data in r['parts']:
        if t==2: c[off:off+len(data)]=data
        else:
            for i in range(len(data)//4):
                n=struct.unpack_from('<I',data,4*i)[0]; p=off+i*BS
                if n: c[p:p+BS]=img[n*BS:(n+1)*BS]
                else: st['bloc creux']+=1
    return bytes(c[:size])
os.makedirs(out,exist_ok=True); lines=[]; paths=[]
def rec(k,path,seen):
    for name,d,o in objs[k]['dir']:
        if name in('.','..'): continue
        r=objs[(d,o)]
        if r['stat'] is None: st['sans stat']+=1; continue
        mode=struct.unpack_from('<H',r['stat'])[0]; st['stat %d octets'%len(r['stat'])]+=1
        size=struct.unpack_from('<Q',r['stat'],8)[0] if len(r['stat'])==44 else struct.unpack_from('<I',r['stat'],8)[0]
        p=path+'/'+name; ty=mode>>12; st['mode %x'%ty]+=1
        if ty==4 and (d,o) not in seen: seen.add((d,o)); rec((d,o),p,seen)
        if ty==8:
            c=content(r,size); st['morceaux directs %d'%sum(t==2 for _,t,_ in r['parts'])]+=1
            open('%s/%d_%d.bin'%(out,d,o),'wb').write(c); lines.append('%d %d %d'%(d,o,size)); paths.append('%s  %d  %s'%(hashlib.sha256(c).hexdigest(),size,p))
rec((1,2),'',{(1,2)})
open(out+'/fichiers.txt','w').write('\n'.join(lines)+'\n'); open(out+'/SHA256.txt','w',encoding='utf-8').write('\n'.join(paths)+'\n')
for k in sorted(st): print(k,st[k])
print(len(lines),'fichiers,',sum(int(l.split()[2]) for l in lines),'octets, plus grand',max((int(l.split()[2]) for l in lines),default=0))
