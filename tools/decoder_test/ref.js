const fs=require('fs');const vm=require('vm');
const src=fs.readFileSync(process.argv[2],'utf8').replace(/^const /mg,'var ');
const out={};let handler=null;
const ctx={log(){},existsState:()=>false,createState(id,v){out[id]=v},setState(id,v){out[id]=v},on(o,f){handler=f},JSON,Math,Date,parseInt,parseFloat,Array,Object};
vm.createContext(ctx);vm.runInContext(src,ctx);
for(const l of fs.readFileSync(0,'utf8').split('\n')){const p=l.trim().split(/\s+/);if(p.length<9)continue;
 ctx.__h=handler;
 handler({state:{val:'0;'+p[0]+';'+p.slice(1).join(' ')}});}
for(const k of Object.keys(out).sort()){console.log(k.replace('0_userdata.0.Heizung.Buderus.','')+'\t'+out[k]);}
