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
      downloads.push({name:this.download,bytes:[...new Uint8Array(buffer)]});
      document.documentElement.dataset.downloads=JSON.stringify(downloads);
    });
  };
})();
