import math, datetime as dt, sys
D2R=math.pi/180
# name: (doodson T s h p N' p1, offset deg, nodal family)
CONS={
 'M2':((2,0,0,0,0,0),0,'M2'),'S2':((2,2,-2,0,0,0),0,'1'),'N2':((2,-1,0,1,0,0),0,'M2'),'K2':((2,2,0,0,0,0),0,'K2'),
 'K1':((1,1,0,0,0,0),90,'K1'),'O1':((1,-1,0,0,0,0),-90,'O1'),'P1':((1,1,-2,0,0,0),-90,'1'),'Q1':((1,-2,0,1,0,0),-90,'O1'),
 '2N2':((2,-2,0,2,0,0),0,'M2'),'MI2':((2,-2,2,0,0,0),0,'M2'),'NI2':((2,-1,2,-1,0,0),0,'M2'),'L2':((2,1,0,-1,0,0),180,'L2'),
 'LM2':((2,1,-2,1,0,0),180,'M2'),'T2':((2,2,-3,0,0,1),0,'1'),'R2':((2,2,-1,0,0,-1),180,'1'),'EP2':((2,-3,2,1,0,0),0,'M2'),
 'J1':((1,2,0,-1,0,0),90,'J1'),'OO1':((1,3,0,0,0,0),90,'OO1'),'2Q1':((1,-3,0,2,0,0),-90,'O1'),
 'M4':((4,0,0,0,0,0),0,'M2^2'),'MS4':((4,2,-2,0,0,0),0,'M2'),'MN4':((4,-1,0,1,0,0),0,'M2^2'),'S4':((4,4,-4,0,0,0),0,'1'),
 'M6':((6,0,0,0,0,0),0,'M2^3'),'M8':((8,0,0,0,0,0),0,'M2^4'),'N4':((4,-2,0,2,0,0),0,'M2^2'),'MKS':((2,0,2,0,0,0),0,'MKS'),
 'M3':((3,0,0,0,0,0),180,'M3'),
 'SA':((0,0,1,0,0,0),0,'1'),'SSA':((0,0,2,0,0,0),0,'1'),'MM':((0,1,0,-1,0,0),0,'MM'),'MF':((0,2,0,0,0,0),0,'MF'),'MSF':((0,2,-2,0,0,0),0,'MSF'),
}
def astro(t):  # t: datetime UTC
    j2000=dt.datetime(2000,1,1,12)
    T=(t-j2000).total_seconds()/86400/36525
    s=218.3164477+481267.88123421*T; h=280.46646+36000.76983*T
    p=83.3532465+4069.0137287*T; N=125.04452-1934.136261*T; p1=282.94+1.7192*T
    hours=t.hour+t.minute/60+t.second/3600+t.microsecond/3.6e9
    tau=15*hours+h-s
    return tau,s,h,p,-N,p1,N
def nodal(fam,N):
    n=N*D2R; c=math.cos; s_=math.sin
    fM2=1.0004-0.0373*c(n)+0.0002*c(2*n); uM2=-2.14*s_(n)
    if fam=='1': return 1,0
    if fam=='M2': return fM2,uM2
    if fam.startswith('M2^'): k=int(fam[3]); return fM2**k,k*uM2
    if fam=='M3': return fM2**1.5,1.5*uM2
    if fam=='K1': return 1.0060+0.1150*c(n)-0.0088*c(2*n)+0.0006*c(3*n), -8.86*s_(n)+0.68*s_(2*n)-0.07*s_(3*n)
    if fam=='O1': return 1.0089+0.1871*c(n)-0.0147*c(2*n)+0.0014*c(3*n), 10.80*s_(n)-1.34*s_(2*n)+0.19*s_(3*n)
    if fam=='K2': return 1.0241+0.2863*c(n)+0.0083*c(2*n)-0.0015*c(3*n), -17.74*s_(n)+0.68*s_(2*n)-0.04*s_(3*n)
    if fam=='J1': return 1.0129+0.1676*c(n)-0.0170*c(2*n)+0.0016*c(3*n), -12.94*s_(n)+1.34*s_(2*n)-0.19*s_(3*n)
    if fam=='OO1': return 1.1027+0.6504*c(n)+0.0317*c(2*n)-0.0014*c(3*n), -36.68*s_(n)+4.02*s_(2*n)-0.57*s_(3*n)
    if fam=='MM': return 1.0-0.1300*c(n)+0.0013*c(2*n), 0
    if fam=='MF': return 1.043+0.414*c(n), -23.7*s_(n)+2.7*s_(2*n)-0.4*s_(3*n)
    if fam=='MSF': return fM2,-uM2
    if fam=='MKS':
        fK2,uK2=nodal('K2',N); return fM2*fK2,uM2+uK2
    if fam=='L2': return fM2,uM2  # approximation
    raise KeyError(fam)
def load(lat,lon,src):
    out={}
    for line in open(sys.argv[1] if len(sys.argv)>1 else 'TICON_3.txt'):
        f=line.split('\t')
        if f[0]==lat and f[1]==lon and f[12]==src: out[f[2].strip()]=(float(f[3])/100,float(f[4]))
    return out
def height(consts,t):
    tau,s,h,p,Np,p1,N=astro(t); ang=(tau,s,h,p,Np,p1); z=0
    for name,(H,G) in consts.items():
        if name not in CONS: continue
        d,off,fam=CONS[name]; f,u=nodal(fam,N)
        V=sum(a*b for a,b in zip(d,ang))+off
        z+=f*H*math.cos((V+u-G)*D2R)
    return z
