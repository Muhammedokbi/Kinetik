// STL -> sıkıştırılmış JS (Int16 konum, Int8 normal, indeks), keskin kenar korumalı normaller
const fs=require('fs'),path=require('path');
const [dir,out]=process.argv.slice(2);
const CREASE=Math.cos(35*Math.PI/180);
const parts={};let totalTris=0,totalVerts=0;
for(const f of fs.readdirSync(dir).filter(f=>f.toLowerCase().endsWith('.stl')).sort()){
  const b=fs.readFileSync(path.join(dir,f));const n=b.readUInt32LE(80);
  // konumları birleştir
  const keyMap=new Map(),P=[],tri=new Uint32Array(n*3);
  for(let i=0;i<n;i++)for(let v=0;v<3;v++){
    const o=84+i*50+12+v*12,x=b.readFloatLE(o),y=b.readFloatLE(o+4),z=b.readFloatLE(o+8);
    const k=Math.round(x*500)+','+Math.round(y*500)+','+Math.round(z*500);
    let id=keyMap.get(k);if(id===undefined){id=P.length/3;keyMap.set(k,id);P.push(x,y,z)}
    tri[i*3+v]=id;
  }
  // yüz normalleri (alan ağırlıklı)
  const FN=new Float64Array(n*3),FU=new Float64Array(n*3),keep=new Uint8Array(n);
  for(let i=0;i<n;i++){const a=tri[i*3],c=tri[i*3+1],d=tri[i*3+2];if(a===c||c===d||a===d)continue;
    const ux=P[c*3]-P[a*3],uy=P[c*3+1]-P[a*3+1],uz=P[c*3+2]-P[a*3+2],vx=P[d*3]-P[a*3],vy=P[d*3+1]-P[a*3+1],vz=P[d*3+2]-P[a*3+2];
    const nx=uy*vz-uz*vy,ny=uz*vx-ux*vz,nz=ux*vy-uy*vx,l=Math.hypot(nx,ny,nz);if(l<1e-12)continue;
    keep[i]=1;FN[i*3]=nx;FN[i*3+1]=ny;FN[i*3+2]=nz;FU[i*3]=nx/l;FU[i*3+1]=ny/l;FU[i*3+2]=nz/l}
  // köşe -> yüz listesi
  const nv=P.length/3,cnt=new Uint32Array(nv+1);
  for(let i=0;i<n;i++)if(keep[i])for(let v=0;v<3;v++)cnt[tri[i*3+v]+1]++;
  for(let i=0;i<nv;i++)cnt[i+1]+=cnt[i];
  const fill=cnt.slice(),adj=new Uint32Array(cnt[nv]);
  for(let i=0;i<n;i++)if(keep[i])for(let v=0;v<3;v++)adj[fill[tri[i*3+v]]++]=i;
  // köşe başına keskin kenar normali, (konum,normal) çiftine göre tekrar birleştir
  const outMap=new Map(),pos=[],nrm=[],idx=[];
  for(let i=0;i<n;i++){if(!keep[i])continue;
    for(let v=0;v<3;v++){const p=tri[i*3+v];let sx=0,sy=0,sz=0;
      for(let j=cnt[p];j<cnt[p+1];j++){const f2=adj[j];if(FU[f2*3]*FU[i*3]+FU[f2*3+1]*FU[i*3+1]+FU[f2*3+2]*FU[i*3+2]>=CREASE){sx+=FN[f2*3];sy+=FN[f2*3+1];sz+=FN[f2*3+2]}}
      const l=Math.hypot(sx,sy,sz)||1,qx=Math.round(sx/l*127),qy=Math.round(sy/l*127),qz=Math.round(sz/l*127);
      const k=p*16777216+((qx+128)<<16)+((qy+128)<<8)+(qz+128);
      let id=outMap.get(k);if(id===undefined){id=pos.length/3;outMap.set(k,id);pos.push(P[p*3],P[p*3+1],P[p*3+2]);nrm.push(qx,qy,qz)}
      idx.push(id)}}
  const mn=[1e9,1e9,1e9],mx=[-1e9,-1e9,-1e9];
  for(let i=0;i<pos.length;i++){const k=i%3;if(pos[i]<mn[k])mn[k]=pos[i];if(pos[i]>mx[k])mx[k]=pos[i]}
  const sc=mx.map((x,i)=>(x-mn[i])||1);
  const q=new Int16Array(pos.length);for(let i=0;i<pos.length;i++){const k=i%3;q[i]=Math.round((pos[i]-mn[k])/sc[k]*65535)-32768}
  const nn=Int8Array.from(nrm);const big=pos.length/3>65535;const ii=big?Uint32Array.from(idx):Uint16Array.from(idx);
  const name=f.replace(/\.stl$/i,'');
  parts[name]={min:mn.map(x=>+x.toFixed(4)),size:sc.map(x=>+x.toFixed(4)),i32:big?1:0,
    p:Buffer.from(q.buffer).toString('base64'),n:Buffer.from(nn.buffer).toString('base64'),i:Buffer.from(ii.buffer).toString('base64')};
  totalTris+=idx.length/3;totalVerts+=pos.length/3;
  console.log(name.padEnd(40),'tris',idx.length/3,'verts',pos.length/3);
}
fs.writeFileSync(out,'/* ARM Studio · gerçek kol parçaları (assets/3DTasarim STL dosyalarından üretildi; birim mm, Y yukarı).\n   Yeniden üretmek için: node tools/stl2js.js assets/3DTasarim assets/arm-model-data.js */\nwindow.ARM_MODEL_PARTS='+JSON.stringify(parts)+';\n');
console.log('TOTAL tris',totalTris,'verts',totalVerts,'bytes',fs.statSync(out).size);
