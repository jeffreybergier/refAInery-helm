// Private fixture process. The parent owns the temporary HOME and supplies
// a one-use synthetic PAT over stdin. No configured services or providers.
import { readFile } from 'node:fs/promises';
import { fileURLToPath } from 'node:url';
import { createPatStore } from '../../refAInery-noc/source/pats.js';
import { listenForWeb } from '../../refAInery-noc/source/web.js';
import { syntheticHub } from './synthetic-hub.mjs';

const id = n => n.toString(16).padStart(64, '0');

async function readBunk({ zone }) {
  const day = new Intl.DateTimeFormat('sv-SE', { timeZone: zone }).format(new Date());
  const end = new Date(Date.parse(day) + 86400000).toISOString().slice(0, 10);
  console.log('Synthetic BUNK read', day, zone);
  return [
    { type:'book', id:id(1), name:'Fixture book' },
    { type:'calendar', id:id(2), name:'Fixture calendar', color:'#0077cc' },
    { type:'occurrence', id:id(3), parent:id(2), title:'Synthetic workshop',
      start:day, end, location:'Studio', allDay:true, recurring:true,
      fields:[{ label:'Title', value:'Synthetic workshop' }, { label:'Date', value:day }] },
    ...[-2, 1, 4].map((offset,i)=>{
      const date=n=>new Date(Date.parse(day)+n*86400000).toISOString().slice(0,10);
      const title=['Planning','Review','Demo'][i];
      return {type:'occurrence',id:id(4+i),parent:id(2),title,start:date(offset),end:date(offset+1),
        location:'Studio',allDay:true,recurring:false,fields:[{label:'Title',value:title}]};
    }),
    ...Array.from({ length:24 }, (_, i) => {
      const name = 'Reader ' + String(i).padStart(2, '0');
      return { type:'contact', id:id(10+i), parent:id(1), name, sort:name, mine:i===0,
        fields:[{ label:'Name', value:name }, { label:'Note', value:'Snow 雪\nSecond line  ' }] };
    })
  ];
}

let token = '';
for await (const chunk of process.stdin) token += chunk;
if (!/^rfn_[0-9a-f]{64}$/.test(token)) throw Error('Expected disposable PAT');
const pats = createPatStore(() => [token]);
await pats.refresh();
const fixture = await syntheticHub({
  noc:fileURLToPath(new URL('../../refAInery-noc/', import.meta.url)), directory:process.cwd()
});
const server = await listenForWeb({
  host:'127.0.0.1', port:0, pats, hub:fixture.hub, bunk:{ store:'/synthetic', readBunk },
  tls:{ key:await readFile('key.pem'), cert:await readFile('ca.pem') }
});
console.log('READY', server.port);
process.once('SIGTERM', async () => {
  await server.close();
  pats.close();
  fixture.close();
});
