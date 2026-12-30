# Python port of PKWare DCL explode (zlib contrib/blast), tables from src/io/Blast.cpp
MAXBITS=13
LITLEN=[11,124,8,7,28,7,188,13,76,4,10,8,12,10,12,10,8,23,8,9,7,6,7,8,7,6,55,8,23,24,12,11,7,9,11,12,6,7,22,5,7,24,6,11,9,6,7,22,7,11,38,7,9,8,25,11,8,11,9,12,8,12,5,38,5,38,5,11,7,5,6,21,6,10,53,8,7,24,10,27,44,253,253,253,252,252,252,13,12,45,12,45,12,61,12,45,44,173]
LENLEN=[2,35,36,53,38,23]
DISTLEN=[2,20,53,230,247,151,248]
BASE=[3,2,4,5,6,7,8,9,10,12,16,24,40,72,136,264]
EXTRA=[0,0,0,0,0,0,0,0,1,2,3,4,5,6,7,8]
def construct(rep):
    length=[]
    for r in rep:
        length += [r&15]*((r>>4)+1)
    count=[0]*(MAXBITS+1)
    for l in length: count[l]+=1
    offs=[0]*(MAXBITS+2)
    for l in range(1,MAXBITS): offs[l+1]=offs[l]+count[l]
    symbol=[0]*len(length)
    for s,l in enumerate(length):
        if l: symbol[offs[l]]=s; offs[l]+=1
    return count,symbol
LIT=construct(LITLEN); LEN=construct(LENLEN); DIST=construct(DISTLEN)

def blast(data, usize=None):
    pos=0; bitbuf=0; bitcnt=0
    n=len(data)
    def bits(need):
        nonlocal pos,bitbuf,bitcnt
        while bitcnt<need:
            if pos>=n: raise EOFError
            bitbuf |= data[pos]<<bitcnt; pos+=1; bitcnt+=8
        v=bitbuf&((1<<need)-1); bitbuf>>=need; bitcnt-=need
        return v
    def decode(h):
        count,symbol=h
        code=first=index=0
        for ln in range(1,MAXBITS+1):
            code |= bits(1)^1
            c=count[ln]
            if code<first+c: return symbol[index+code-first]
            index+=c; first+=c; first<<=1; code<<=1
        raise ValueError('bad code')
    lit=bits(8); dic=bits(8)
    assert lit<=1 and 4<=dic<=6
    out=bytearray()
    while True:
        if bits(1):
            s=decode(LEN); ln=BASE[s]+bits(EXTRA[s])
            if ln==519: break
            sh=2 if ln==2 else dic
            dist=(decode(DIST)<<sh)+bits(sh)+1
            if dist>len(out): raise ValueError('bad dist')
            st=len(out)-dist
            if dist>=ln: out += out[st:st+ln]
            else:
                for i in range(ln): out.append(out[st+i])
        else:
            out.append(decode(LIT) if lit else bits(8))
    return bytes(out)
