"""Random FLAC writer for the features real encoders rarely use: python3 tests/fuzzflac.py seed out.flac out.s16 [mono]
Mixes subframe types, orders 0-32, coefficient precisions, wasted bits, escape and 5-bit Rice partitions, odd block sizes,
stereo modes and signals that overflow 16 bits in the side channel. Writes the exact samples a decoder must return."""
import os,sys,numpy as np
log=(lambda *a:print(*a,end=' ')) if os.environ.get('FZ') else (lambda *a:None)
g=np.random.default_rng(int(sys.argv[1])); mono=len(sys.argv)>4; R=lambda a,b:int(g.integers(a,b+1))
def crc(d,poly,w):
    c=0
    for x in d:
        c^=x<<(w-8)
        for _ in range(8): c=((c<<1)^(poly if c>>(w-1)&1 else 0))&((1<<w)-1)
    return c
F=lambda v,n:format(int(v)&((1<<n)-1),'0%db'%n) if n else ''
def signal(n):
    k=R(0,7); t=np.arange(n); x=sum(np.sin(t*g.uniform(.01,1.5)+g.uniform(0,6)) for _ in range(3))/3
    if k==0: return np.zeros(n)+R(-9,9)
    if k==1: return g.standard_normal(n)*R(1,9000)
    if k==2: return x*4
    if k==3: y=x*300; y[g.integers(0,n,3)]=g.choice([-32768,32767],3); return y          # spikes: very long unary codes
    if k==4: return np.sign(x)*32767
    return x*R(100,32767)+g.standard_normal(n)*R(0,60)
def residual(o,r,bs,order):
    ps=[p for p in range(9) if bs%(1<<p)==0 and bs>>p>=order]; p=ps[R(0,len(ps)-1)]; m=R(0,3)==0; o+=[F(m,2),F(p,4)]; pb=5 if m else 4; i=0
    for q in range(1<<p):
        n=(bs>>p)-(order if q==0 else 0); s=[int(v) for v in r[i:i+n]]; i+=n
        w=max([v.bit_length()+1 if v>=0 else (-v-1).bit_length()+1 for v in s] or [0]); w=0 if not any(s) else w
        if R(0,9)==0 and w<32: log('esc%d'%w); o+=[F((1<<pb)-1,pb),F(w,5)]; o+=[F(v,w) for v in s]; continue
        u=[2*v if v>=0 else -2*v-1 for v in s]; k=max(0,int(np.log2(max(1,np.mean(u or [0])))))+R(-1,1); k=min(max(k,0),30 if m else 14)
        if u: k=max(k,max(0,int(max(u)).bit_length()-13)) if m or max(u)>>14<9000 else k
        log('k%d/%d'%(k,max(u or [0])>>k)); o.append(F(k,pb)); o+=['0'*(v>>k)+'1'+F(v,k) for v in u]
def sub(o,x,bps):
    bs=len(x); w=0
    while w<bps-2 and x.any() and not (x&((2<<w)-1)).any(): w+=1
    x=x>>w; b=bps-w; hdr=lambda t:'0'+F(t,6)+('1'+'0'*(w-1)+'1' if w else '0'); k=R(0,9); log('\n  bps%d w%d'%(bps,w))
    if (x==x[0]).all() and k<8: o+=[hdr(0),F(x[0],b)]; return
    if k==0: o.append(hdr(1)); o+=[F(v,b) for v in x]; return
    if k<4:
        c=[[],[1],[2,-1],[3,-3,1],[4,-6,4,-1]][min(R(0,4),bs)]; order=len(c); sh=0; log('fixed%d'%order); o.append(hdr(8+order)); o+=[F(v,b) for v in x[:order]]
    else:
        order=min([R(1,12),R(1,12),R(7,12),R(13,32)][R(0,3)],bs); prec=R(5,15); y=x.astype(float); X=np.zeros((bs-order,order))
        for j in range(order): X[:,j]=y[order-1-j:bs-1-j]
        a=np.linalg.lstsq(X+1e-3*g.standard_normal(X.shape),y[order:],rcond=1e-6)[0] if bs>2*order else np.zeros(order)
        top=max(abs(a).max(),1e-9); sh=min(15,max(0,int(np.floor(np.log2(((1<<prec-1)-1)/top))))); c=[max(-(1<<prec-1),min((1<<prec-1)-1,int(round(v*2**sh)))) for v in a]
        log('lpc%d p%d s%d'%(order,prec,sh)); o.append(hdr(31+order)); o+=[F(v,b) for v in x[:order]]; o+=[F(prec-1,4),F(sh,5)]; o+=[F(v,prec) for v in c]
    p=np.zeros(bs-order,dtype=object if order>12 else np.int64)
    for j in range(order): p=p+x[order-1-j:bs-1-j]*c[j]
    r=x[order:]-(p>>sh); assert not len(r) or abs(r).max()<2**31; residual(o,r,bs,order)
out=[]; frames=[]; pos=0
while pos<70000:
    bs=[R(16,4608),R(1,40),4096,4608,192,1152][R(0,5)]; e=.0 if R(0,1) else 1.
    l=np.clip(np.round(signal(bs)),-32768,32767).astype(np.int64); r=np.clip(np.round(signal(bs) if e else -l*g.uniform(.5,1)),-32768,32767).astype(np.int64)
    if R(0,5)==0: s=R(1,6); l=l>>s<<s; r=r>>s<<s
    ca=0 if mono else [1,8,9,10][R(0,3)]; v=pos; u=[v] if v<128 else None
    if u is None:
        u=[]; n=1
        while v>>(6*n+(6-n)): n+=1
        u=[(0xff<<(7-n)&0xff)|v>>(6*n)]+[0x80|v>>(6*i)&63 for i in range(n-1,-1,-1)]
    h=[0xff,0xf9,0x70|9,ca<<4|4<<1]+u+[bs-1>>8,bs-1&255]; h.append(crc(h,7,8)); o=[]; log('\n@%d n%d ca%d'%(pos,bs,ca))
    a,b={0:(l,l),1:(l,r),8:(l,l-r),9:(l-r,r),10:(l+r>>1,l-r)}[ca]
    sub(o,a,17 if ca==9 else 16); 
    if ca: sub(o,b,17 if ca in(8,10) else 16)
    o=''.join(o); o+='0'*(-len(o)%8); d=bytes(h)+int('1'+o,2).to_bytes(len(o)//8+1,'big')[1:]; frames.append(d+crc(d,0x8005,16).to_bytes(2,'big'))
    out.append(np.stack([l,l if mono else r],1)); pos+=bs
si=(16).to_bytes(2,'big')+(4608).to_bytes(2,'big')+bytes(6)+((44100<<44)|((0 if mono else 1)<<41)|(15<<36)|pos).to_bytes(8,'big')+bytes(16)
open(sys.argv[2],'wb').write(b'fLaC\x00\x00\x00\x22'+si+b'\x81\x00\x00\x05hello'+b''.join(frames)); np.concatenate(out).astype('<i2').tofile(sys.argv[3])
