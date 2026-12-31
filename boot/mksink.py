#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mksink.py BASE.dtb OUT.dtb OVERLAY... : let vendor overlays land in one disabled dummy node.
Every label the overlays need resolves to /dtbo-void/sink, so no real mainline node is changed."""
import subprocess as sp,sys,shutil
def run(*a): return sp.run(a,capture_output=True,text=True,check=True).stdout
base,out,*ovs=sys.argv[1:]
labels=set()
for o in ovs: labels|=set(run('fdtget','-p',o,'/__fixups__').split())
# highest phandle in use
def walk(n):
    yield n
    for c in run('fdtget','-l',base,n).split('\n'):
        if c: yield from walk(n.rstrip('/')+'/'+c)
import re
def phandles(b):
    d=open(b,'rb').read(); import struct
    _,tot,so,st,_,_,_,_,ss,sz=struct.unpack('>10I',d[:40]); p=so; hi=0
    while True:
        t,=struct.unpack('>I',d[p:p+4]); p+=4
        if t==1: p=d.index(b'\0',p)+1; p=(p+3)&~3
        elif t==3:
            l,n=struct.unpack('>2I',d[p:p+8]); p+=8; e=d.index(b'\0',st+n); name=d[st+n:e]
            if name in(b'phandle',b'linux,phandle'): hi=max(hi,struct.unpack('>I',d[p:p+4])[0])
            p=(p+l+3)&~3
        elif t==9: return hi
ph=phandles(base)+1
shutil.copyfile(base,out)
run('fdtput','-c',out,'/dtbo-void'); run('fdtput','-t','s',out,'/dtbo-void','status','disabled'); run('fdtput','-c',out,'/dtbo-void/sink')
run('fdtput','-t','u',out,'/dtbo-void/sink','phandle',str(ph)); run('fdtput','-c',out,'/__symbols__')
for l in sorted(labels): run('fdtput','-t','s',out,'/__symbols__',l,'/dtbo-void/sink')
print(len(labels),'labels -> /dtbo-sink, phandle',ph)
for o in ovs:
    r=sp.run(['fdtoverlay','-i',out,'-o',out+'.merged',o],capture_output=True,text=True)
    ids=[run('fdtget','-t','u',o,'/',k).strip() if k in run('fdtget','-p',o,'/').split() else '-' for k in('qcom,msm-id','qcom,board-id')]
    ob=sp.run(['fdtoverlay','-i',base,'-o','/dev/null',o],capture_output=True)
    print(o.split('/')[-1],'msm/board',ids,'| original DTB:', 'applies' if ob.returncode==0 else 'FAILS','| sink DTB:','applies' if r.returncode==0 else 'FAILS '+r.stderr[:200])
    if r.returncode==0:
        a=set(run('fdtget','-l',out,'/').split()); b=set(run('fdtget','-l',out+'.merged','/').split())
        bad=[n for n in ('/soc@0','/chosen','/reserved-memory','/cpus') if run('fdtget','-l',out,n)!=run('fdtget','-l',out+'.merged',n)]
        print('   new root nodes:',sorted(b-a),'| real nodes changed:',bad or 'none','| model:',run('fdtget',out+'.merged','/','model').strip(),'| status:',run('fdtget',out+'.merged','/dtbo-void','status').strip())
