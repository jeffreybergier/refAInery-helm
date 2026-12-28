import assert from 'node:assert/strict';
import { match } from './browser.mjs';

const headings = ['one','two','three','four','five','six'].map(n=>`Heading ${n}`);
const url = 'https://example.invalid/guide';
const flow = `Style **Style** / *Style* / ***Style*** with \`Style\` and ~~Strike~~ then [Safe link](${url}) followed by plain words that should wrap naturally to the following line and reach Flow end.`;
const plain = 'Style Style / Style / Style with Style and Strike then Safe link followed by plain words that should wrap naturally to the following line and reach Flow end.';
const soft = 'Soft break continues here.', hard = 'Hard break starts here.', end = 'Last paragraph.';
export const themeFixture = {
  documentProbe:true,
  markdown:[...headings.map((text,i)=>`${'#'.repeat(i+1)} ${text}`), flow,
    'Soft break\ncontinues here.  \n'+hard, end, ...Array(14).fill('Extra paragraph to force expansion.')].join('\n\n'),
};

function layout(s, context) {
  // Ignore the Photos timeline drawn underneath the reader. At the sheet top
  // the second Heading one starts the reader; stop at the last fixture block.
  const start = s.labels.findLastIndex(l=>l.screen===s.leaf && l.text===headings[0]);
  const stop = s.labels.findIndex((l,i)=>i>start && l.screen===s.leaf && l.text===end);
  assert.ok(start>=0 && stop>start,`${context}: full document painted`);
  const blocks = s.labels.slice(start,stop+1);
  for (const l of blocks) assert.ok(l.x>=20 && l.x+l.w<=s.width-18 && l.y>=50 && l.y+l.h<=s.height,
    `${context}: unclipped run ${JSON.stringify(l.text)}`);
  const titles = blocks.slice(0,6), [softRun,hardRun,last] = blocks.slice(-3);
  assert.deepEqual(titles.map(l=>l.text),headings,`${context}: all six headings ordered`);
  assert.ok(titles.slice(1).every((l,i)=>l.size<titles[i].size && l.y>titles[i].y),`${context}: heading hierarchy`);
  assert.deepEqual([softRun.text,hardRun.text,last.text],[soft,hard,end],`${context}: soft/hard breaks and paragraph order`);
  const step = hardRun.y-softRun.y;
  assert.ok(step>=hardRun.size && step<=2*hardRun.size,`${context}: explicit hard break is exactly one normal line`);
  const runs = blocks.slice(6,-3);
  assert.equal(runs.map(l=>l.text).join(''),plain,`${context}: no lost, reordered or inserted text/spaces`);
  const rows = Map.groupBy(runs,l=>l.y);
  let previousY;
  for (const [y,line] of rows) {
    if (previousY!==undefined) assert.equal(y-previousY,step,`${context}: normal wrap spacing`);
    assert.equal(line[0].x,runs[0].x,`${context}: wrap to left margin`);
    for (const [i,l] of line.entries()) if (i) {
      const gap = l.x-(line[i-1].x+line[i-1].w);
      assert.ok(gap>=-2 && gap<=runs[0].size/2,`${context}: inline advance for ${JSON.stringify(l.text)} (${gap}px)`);
    }
    previousY=y;
  }
  // Blank space separates blocks, not style transitions. Use baselines for
  // differently sized headings instead of comparing their texture tops.
  const boundaries = [...titles,runs[0]];
  for (let i=1;i<boundaries.length;i++) {
    const a = boundaries[i-1], b = boundaries[i];
    assert.equal(b.y+b.size-a.y-a.size,2*step,`${context}: spacing after ${a.text}`);
  }
  assert.equal(softRun.y-previousY,2*step,`${context}: spacing after wrapped paragraph`);
  assert.equal(last.y-hardRun.y,2*step,`${context}: spacing before last paragraph`);
  const [bold,italic,mixed,code] = runs.filter(l=>l.text==='Style');
  const regular = runs.find(l=>l.text==='Style ');
  assert.ok(bold && italic && mixed && regular && code,`${context}: all style samples`);
  const strike = runs.find(l=>l.text==='Strike'), link = runs.find(l=>l.text==='Safe link');
  assert.ok(strike && link,`${context}: strike and link runs`);
  assert.equal(new Set([runs[0],bold,italic,mixed].map(l=>l.y)).size,1,`${context}: mixed styles share a line`);
  return { lines:rows.size, link, samples:[...titles, runs[0], bold, italic, mixed,
    regular, code,strike,link] };
}

// Runs in pw's read-only browser world against the final composited frame.
// This does not inspect font/style flags, CSS, private palette or renderer state.
function sampleInk(rects) {
  const canvas = document.getElementById('helm-frame');
  const {ratio,frame} = JSON.parse(canvas.dataset.state);
  const ctx = canvas.getContext('2d');
  const mode = counts=>[...counts].sort((a,b)=>b[1]-a[1])[0]?.[0];
  const add = (counts,c)=>counts.set(c,(counts.get(c)||0)+1);
  const rgb = n=> [n>>>16,(n>>>8)&255,n&255];
  return {frame, runs:rects.map(({x,y,w,h,size})=>{
    const width=Math.round(w*ratio), height=Math.round(h*ratio);
    const data=ctx.getImageData(Math.round(x*ratio),Math.round(y*ratio),width,height).data;
    const at=i=>data[4*i]*65536+data[4*i+1]*256+data[4*i+2];
    const glyphs=new Map();
    // Use the glyph interior, not the texture padding (which extends below
    // the code chip), or the separate underline below a link's glyphs.
    for(let row=Math.round(ratio);row<Math.round((size+2)*ratio);row++)
      for(let col=0;col<width;col++) add(glyphs,at(row*width+col));
    const background=mode(glyphs);
    glyphs.delete(background);
    const ink=mode(glyphs);
    let stroke=0, first=width;
    const mask=[];
    for(let row=0;row<height;row++) {
      let span=0;
      const cols=[];
      for(let col=0;col<width;col++) {
        if(ink!==undefined && at(row*width+col)===ink) {
          span++;
          stroke=Math.max(stroke,span);
          cols.push(col); first=Math.min(first,col);
        } else span=0;
      }
      mask.push(cols);
    }
    return {background:rgb(background),ink:ink===undefined?null:rgb(ink),
      pixels:glyphs.get(ink)||0, stroke:stroke/width,
      shape:mask.map(cols=>cols.map(col=>col-first).join(',')).join(';')};
  })};
}

const luminance = rgb => rgb.map(c=>c/255).map(c=>c<=0.04045 ? c/12.92 : ((c+0.055)/1.055)**2.4)
  .reduce((sum,c,i)=>sum+c*[0.2126,0.7152,0.0722][i],0);
const contrast = (a,b) => (Math.max(a,b)+0.05)/(Math.min(a,b)+0.05);

async function paint(d,s,samples,theme,context) {
  const actual = await d.read(`(${sampleInk.toString()})(${JSON.stringify(samples)})`);
  assert.equal(actual.frame,s.frame,`${context}: metadata and pixels describe one frame`);
  const ratios = actual.runs.map(({background,ink,pixels},i)=>{
    assert.ok(ink && pixels>=12*s.ratio**2,`${context}: visible glyph ink for ${samples[i].text}`);
    const bg=luminance(background), fg=luminance(ink), ratio=contrast(bg,fg);
    assert.ok(theme==='cleanroom' ? fg<bg : fg>bg,`${context}: theme polarity for ${samples[i].text}`);
    assert.ok(ratio>=4.5,`${context}: ${samples[i].text} contrast ${ratio.toFixed(2)} < 4.5`);
    return ratio;
  });
  const [body,bold,italic,mixed,regular,code,strike,link] = actual.runs.slice(headings.length);
  assert.equal(new Set([bold,italic,mixed,regular,code].map(r=>r.shape)).size,5,
    `${context}: same word must have distinct plain, bold, italic, combined and code glyphs`);
  assert.notDeepEqual(code.background,body.background,`${context}: visible inline code background`);
  assert.ok(strike.stroke>=0.8,`${context}: continuous strike-through`);
  assert.ok(link.stroke>=0.8,`${context}: continuous link underline`);
  assert.notDeepEqual(link.ink,body.ink,`${context}: distinguish link ink from prose`);
  d.log.push({check:'composited document paint',theme,width:s.width,frame:s.frame,
    samples:actual.runs.map(({background,ink,pixels,stroke},i)=>({text:samples[i].text,
      contrast:ratios[i].toFixed(2),background,ink,pixels,stroke}))});
}

export async function checkDocumentTheme({driver:d,capture}) {
  for (const theme of ['after-hours','cleanroom']) {
    const toggle = theme==='after-hours' ? 'Use Cleanroom' : 'Use After Hours';
    if(theme==='cleanroom') {
      await d.follow('#/');
      await d.click('Use Cleanroom');
    }
    await d.wait(s=>match(s,toggle,'controls'),`active ${theme} theme`);
    await d.resize(320);
    await d.open('Photos');
    await d.click(/Read more/);
    const widths=[];
    for(const width of [320,640]) {
      await d.resize(width);
      const s=await d.wait(s=>match(s,'Done','controls') && match(s,end),`full reader ${theme} ${width}`);
      const context=`${theme} ${width}px`;
      const {lines,link,samples}=layout(s,context);
      await paint(d,s,samples,theme,context);
      widths.push(lines);
      await capture(`${theme}-${width}`);
      const before=await d.documentCalls();
      await d.at(link.x+link.w/2,link.y+link.h/2);
      await d.wait(async()=> (await d.documentCalls()).length>before.length,`safe link activated ${context}`);
      assert.deepEqual(await d.documentCalls(),[...before,['open',url,'_blank','noopener,noreferrer']],context);
    }
    assert.ok(widths[1]>1 && widths[0]>widths[1],`${theme}: ${widths.join(' → ')} lines should reflow`);
    d.log.push({check:'reflow',theme,narrowLines:widths[0],wideLines:widths[1]});
    await d.click('Done');
    await d.wait(s=>s.title==='Photos' && !match(s,'Done','controls'),'dismiss reader');
  }
}
