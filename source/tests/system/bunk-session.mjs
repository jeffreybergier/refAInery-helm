import { createServer, request } from 'node:http';
import { once } from 'node:events';
import { randomBytes } from 'node:crypto';
import { createPatStore } from '../../../../refAInery-noc/source/pats.js';

// Cookies are not port-scoped. Keep the disposable NOC session entirely
// server-side, on a separate loopback IP from normal browser origins.
export function bunkSession(readBunk, record) {
  const pat = 'rfn_'+randomBytes(32).toString('hex');
  let active = true;
  const pats = createPatStore(() => active ? [pat] : []);
  const ip = '127.0.0.2';
  return {
    pats, bunk:{store:'/synthetic',readBunk},
    async connect(port) {
      const id = pats.login(pat);
      if (!id || pats.session(id)!==pats.authenticate(pat)) throw Error('Missing fixture PAT session');
      const host = '127.0.0.1:'+port;
      const server = createServer((req,res) => {
        const authority = ip+':'+server.address().port;
        if (req.headers.host!==authority || !req.url.startsWith('/') ||
            (req.headers.origin && req.headers.origin!=='http://'+authority) ||
            !['none','same-origin',undefined].includes(req.headers['sec-fetch-site']))
          return res.writeHead(403).end();
        const headers = {...req.headers,host,cookie:'rfn_session='+id};
        delete headers.authorization;
        if (headers.origin) headers.origin='http://'+host;
        const upstream = request({hostname:'127.0.0.1',port,path:req.url,method:req.method,headers}, reply => {
          if ([401,403].includes(reply.statusCode))
            record({kind:'denied',path:req.url.split('?')[0],status:reply.statusCode});
          if (req.url.startsWith('/api/bunk/'))
            record({kind:'bunk',method:req.method,status:reply.statusCode,scoped:!!headers['x-refainery-cache-scope']});
          delete reply.headers['set-cookie'];
          res.writeHead(reply.statusCode,reply.headers);
          reply.on('error',()=>res.destroy()).pipe(res);
        });
        res.on('close',()=>upstream.destroy());
        upstream.on('error',()=>res.destroy());
        req.pipe(upstream);
      });
      server.listen(0,ip);
      await once(server,'listening');
      return {
        url:'http://'+ip+':'+server.address().port+'/', protectedUrl:'http://'+host+'/',
        async revokeBunkPat() {
          // Keep sending the same cookie; only the real PAT store changes.
          active = false;
          await pats.refresh();
          if (pats.authenticate(pat) || pats.session(id)) throw Error('Fixture PAT is still authorized');
          record({kind:'bunk-pat-revoked'});
        },
        close() {
          return new Promise(resolve => { server.close(resolve); server.closeAllConnections(); });
        }
      };
    }
  };
}
