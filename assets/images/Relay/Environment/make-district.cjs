/* node make-district.cjs [blocks across] [blocks down] [seed] [filename.tmj] */
const fs=require('node:fs'),path=require('node:path');
const [nx=2,ny=2,seed=12]=process.argv.slice(2,5).map(Number);
if(![nx,ny,seed].every(Number.isSafeInteger)||nx<1||ny<1||nx*ny>1024)throw Error('Use 1 to 1024 blocks and an integer seed')
const target=process.argv[5]||'Generated.tmj';
const tiles=require('./district.json').tiles;
const w=17*nx,h=13*ny,n=w*h,sz=256;
let s=seed>>>0;
const rand=m=>(s=(Math.imul(s,1664525)+1013904223)>>>0,Math.floor(s/4294967296*m));
const ground=Array(n).fill(0),paint=ground.slice(),pipes=ground.slice(),walls=ground.slice(),objects=[],canopy=[];
const road=(x,y)=>x%17>=14||x%17<2||y%13>=11||y%13<2;
function mask(x,y,f){return +f(x,y)+2*f(x+1,y)+4*f(x+1,y+1)+8*f(x,y+1)}
for(let y=0;y<h;y++)for(let x=0;x<w;x++){
 let i=y*w+x,a=x%17,b=y%13;
 let v=mask(x,y,(x,y)=>!road(x,y));
 ground[i]=1+(v===0?32+rand(4):v===15?36+rand(4):48+v);
 if(a>=2&&a<=12){
 if(b===12)paint[i]=118;
 if((a===3||a===11)&&[0,11,12].includes(b))paint[i]=119;
 if(b===11&&a===6)paint[i]=124;
 if(b===0&&a===8)paint[i]=122;
 }
 if(b>=2&&b<=9){
 if(a===16)paint[i]=117;
 if((b===3||b===8)&&[0,15,16].includes(a))paint[i]=120;
 if(b===6&&a===15)paint[i]=123;
 if(b===5&&a===0)paint[i]=121;
 }
}
let next=1;
for(let by=0;by<ny;by++)for(let bx=0;bx<nx;bx++){
 const X=17*bx+2,Y=13*by+2,I=(x,y)=>(Y+y)*w+X+x;
 function put(x,y,id,size=1,over=false){
 (over?canopy:objects).push({id:next++,gid:id+1,name:tiles[id].name,type:tiles[id].group,x:(X+x+.5-size/2)*sz,y:(Y+y+.5+size/2)*sz,width:size*sz,height:size*sz,rotation:0,visible:true})
 }
 function line(layer,x,y,a,b){let dx=Math.sign(a-x),dy=Math.sign(b-y);while(true){layer[I(x,y)]=1;if(x===a&&y===b)break;x+=dx;y+=dy}}
 const wall=(...a)=>line(walls,...a),pipe=(...a)=>line(pipes,...a)
 let zone=(bx+by*2+seed+4*rand(5))&3;
 if(zone===0){
 wall(0,0,10,0);wall(0,1,0,5);wall(10,1,10,3);wall(1,7,3,7);wall(8,7,10,7);
 for(let y=1;y<=2;y++)for(let x=1;x<5;x++)put(x,y,[0,2,9,3][rand(4)]);
 put(8.7,1.8,7,1.5);put(7,1.5,5,1.25);put(9.4,5.9,8,1.05);put(8.4,6,28,.76);
 put(2,5,12,1.4);put(3.2,5,4,.72);put(1,6,13,.83);put(6,4,11,.65);put(5,1,14,.67);
 for(let x=4;x<8;x++)paint[I(x,7)]=125;
 }else if(zone===1){
 for(let x of [1,5,9]){put(x,1,25,1.85);put(x-.5,2.25,26,.69);put(x+.4,2.25,x===5?9:26,.69)}
 for(let x of [0,2.5,7.5,10]){put(x,5,27,1.04);put(x-.2,4.7,24,1.56,true)}
 for(let x of [0,3,7,10])put(x,7,21,.82);
 put(5,6.6,23,1.13);put(5,4,11,.65);put(10.3,2.1,29,.72)
 }else if(zone===2){
 for(let y=0;y<8;y++)for(let x=0;x<11;x++){
 let f=mask(x,y,(i,j)=>i!==5&&i!==6&&j!==4&&j!==5);
 ground[I(x,y)]=1+(f===0?40+rand(4):f===15?44+rand(4):64+f)
 }
 for(let x of [.5,2.9,7.1,9.5])for(let y of [.7,6.35])put(x,y,16+rand(4),2.1+rand(4)*.1,true)
 for(let x of [2.4,7.6])put(x,3.54,23,1.42);
 put(5,3.6,31,2.35);put(5,0,21,1);put(5,7,20,1);
 for(let y of [2.5,4.6])for(let x of [0,10])put(x,y,22,1.05)
 }else{
 wall(0,0,0,6);wall(1,0,4,0);wall(7,0,10,0);wall(10,1,10,7);wall(4,4,4,7);
 pipe(1,1,8,1);pipe(2,1,2,5);pipe(8,1,8,3);pipe(6,1,6,3);
 put(2,5,7,1.72);put(8,3,6,1.55);put(6,3,6,1.55);
 put(1,6.5,30,1);put(3,6.5,10,.88);put(9,6,4,.83);put(9,5,4,.83);put(5.3,6.5,1,.75);
 paint[I(7,6)]=127;put(3.3,3,15,.7)
 }
 put(11.9,6.5,11,.65);put(5.4,9.2,15,.56)
}
for(const [a,base] of [[walls,80],[pipes,96]])for(let i=0;i<n;i++)if(a[i])a[i]=base+1+Number(!!a[i-w])+2*Number(i%w<w-1&&!!a[i+1])+4*Number(!!a[i+w])+8*Number(i%w>0&&!!a[i-1])
const layers=[ground,paint,pipes,walls,objects,canopy].map((data,i)=>({name:['Ground','Road paint','Services','Walls','Street objects','Canopy'][i],id:i+1,x:0,y:0,opacity:1,visible:true,...(i<4?{type:'tilelayer',data,width:w,height:h}:{type:'objectgroup',draworder:'topdown',objects:data})}))
const map={type:'map',version:'1.10',tiledversion:'1.10.2',orientation:'orthogonal',renderorder:'right-down',infinite:false,width:w,height:h,tilewidth:sz,tileheight:sz,nextobjectid:next,nextlayerid:7,layers,tilesets:[{firstgid:1,source:path.relative(path.dirname(path.resolve(target)),path.join(__dirname,'District.tsj')).split(path.sep).join('/')}]}
fs.writeFileSync(target,JSON.stringify(map));console.log(target,w,h,objects.length+canopy.length)
