// Observe the browser boundary in the disposable fixture only. Do not create
// real files in the user's Downloads directory during a browser test.
(() => {
  const blobs=new Map();
  const create=URL.createObjectURL.bind(URL);
  URL.createObjectURL=blob=>{
    const url=create(blob);
    if (blob.type==='application/octet-stream') blobs.set(url,blob);
    return url;
  };
  const downloads=[];
  const click=HTMLAnchorElement.prototype.click;
  HTMLAnchorElement.prototype.click=function() {
    const blob=blobs.get(this.href);
    if (!blob) return click.call(this);
    blob.arrayBuffer().then(buffer=>{
      const bytes=new Uint8Array(buffer);
      downloads.push(bytes.length>1024 ? {name:this.download,size:bytes.length,allX:bytes.every(b=>b===120)} :
        {name:this.download,bytes:[...bytes]});
      document.documentElement.dataset.downloads=JSON.stringify(downloads);
    });
  };
})();
