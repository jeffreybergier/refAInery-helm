#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <cJSON.h>
#include "markdown.h"
#include "text_cluster.h"

// @relation(RF-SW-TEST-HELM-DOC-001, RF-SW-TEST-DOC-003, RF-SW-TEST-HELM-DOC-002, RF-SW-TEST-HELM-DOC-003, RF-SW-TEST-HELM-DOC-004, scope=range_start, role=Test)
static void reference(void)
{
  FILE *f=fopen("../refAInery-spec/fixtures/document-read/common.json","rb");
  if (!f) { puts("Sibling SPEC reference not installed"); return; }
  char buf[16384];
  size_t n=fread(buf,1,sizeof buf,f);
  fclose(f);
  cJSON *fixture=cJSON_ParseWithLength(buf,n);
  assert(fixture);
  RFMarkdown d={0};
  for (int width=320;width<=960;width+=640) {
    assert(rf_markdown(&d,cJSON_GetObjectItem(fixture,"markdown")->valuestring,width));
    for (int i=0;i<6;i++) assert(d.blocks[i].heading==i+1);
    int combined=0,strike=0,links=0,task=0,ordered=0,nested=0;
    for (int i=0;i<d.count;i++) {
      RFMarkdownRun *r=d.runs+i;
      combined|=(r->face&3)==3;
      strike|=r->strike;
      if (r->url) {
        assert(!strncmp(r->url,"https://example.invalid/",24));
        assert(rf_md_hit(&d,r->row,r->x)==i);
        links++;
      }
    }
    for (int i=0;i<d.nblocks;i++) {
      RFBlock *b=d.blocks+i;
      ordered|=!strcmp(b->marker,"3.");
      task|=b->task;
      nested|=b->quote==2;
    }
    assert(ordered && task==3 && nested && combined && strike && links>=2);
    cJSON *item;
    cJSON_ArrayForEach(item,cJSON_GetObjectItem(fixture,"copy")) {
      int matches=0;
      for (int i=0;i<d.nblocks;i++)
        matches+=rf_md_copy(&d,i) && !strcmp(rf_md_copy(&d,i),cJSON_GetObjectItem(item,"text")->valuestring);
      assert(matches==1);
    }
  }
  rf_markdown_clear(&d);
  cJSON_Delete(fixture);
}
// @relation(RF-SW-TEST-HELM-DOC-001, RF-SW-TEST-DOC-003, RF-SW-TEST-HELM-DOC-002, RF-SW-TEST-HELM-DOC-003, RF-SW-TEST-HELM-DOC-004, scope=range_end)

// @relation(RF-SW-TEST-HELM-DOC-005, RF-SW-TEST-HELM-DOC-006, RF-SW-TEST-HELM-DOC-008, RF-SW-TEST-HELM-DOC-012, scope=range_start, role=Test)
static void flow(void)
{
  RFMarkdown d={0};
  assert(rf_markdown(&d,"```\n\t012345678901234567890123456789  \n```\n\n"
    "|a|b|c|d|e|\n|---|---|---|---|---|\n|1|2|3|4|5|\n\n"
    "Hi *there* 日本語です。日本語です。日本語です。日本語です。\n\nLast",144));
  assert(!strcmp(rf_md_copy(&d,0),"\t012345678901234567890123456789  "));
  assert(!strcmp(rf_md_copy(&d,1),"a\tb\tc\td\te\n1\t2\t3\t4\t5"));
  assert(rf_md_pan(&d,0,1000) && d.blocks[0].pan>0 && !d.blocks[1].pan);
  assert(rf_md_pan(&d,1,1000) && !rf_md_pan(&d,2,1000));
  int row=d.blocks[3].row;
  assert(rf_md_reflow(&d,440,&row) && row==d.blocks[3].row);
  // @relation(RF-SW-TEST-DOC-003, scope=range_start, role=Test)
  assert(rf_markdown(&d,"Soft\nbreak  \nline; \\*literal\\* &amp; &#x65;&#x301; <b>",150));
  assert(!strcmp(rf_md_copy(&d,0),"Soft break\nline; *literal* & é <b>"));
  // @relation(RF-SW-TEST-DOC-003, scope=range_end)
  assert(rf_markdown(&d,"> ```\n> \tindented\n> ```",180));
  assert(!strcmp(rf_md_copy(&d,0),"\tindented"));
  assert(rf_markdown(&d,"- First paragraph\n\n  Second paragraph\n  - nested",240));
  assert(!strcmp(rf_md_copy(&d,0),"First paragraph\n\nSecond paragraph"));
  assert(rf_markdown(&d,"Short medium sized words",135));
  assert(d.runs[0].n==6 && d.runs[1].row>d.runs[0].row);
  assert(rf_markdown(&d,"文章日本語、文章日本語。",125));
  for (int i=1;i<d.count;i++) assert(strncmp(d.runs[i].text,"、",3));
  assert(rf_md_literal(&d,"**raw**\n# field",160));
  assert(!strcmp(rf_md_copy(&d,0),"**raw**\n# field"));
  rf_markdown_clear(&d);
  const char *clusters[]={"👩‍💻","🇯🇵","é","が","क्ष","🏳️‍🌈"};
  for (size_t i=0;i<sizeof clusters/sizeof *clusters;i++)
    assert(text_cluster(clusters[i],strlen(clusters[i]))==strlen(clusters[i]));
}
// @relation(RF-SW-TEST-HELM-DOC-005, RF-SW-TEST-HELM-DOC-006, RF-SW-TEST-HELM-DOC-008, RF-SW-TEST-HELM-DOC-012, scope=range_end)

// @relation(RF-SW-TEST-HELM-DOC-010, RF-SW-TEST-DOC-005, RF-SW-TEST-HELM-DOC-011, RF-SW-TEST-HELM-DOC-013, scope=range_start, role=Test)
static void limits(void)
{
  RFMarkdown d={0};
  assert(rf_external_link("HtTPs://example.invalid/path?x=1&y=2"));
  assert(!rf_external_link("https://:42") && !rf_external_link("http://a@b/") &&
    !rf_external_link("http://a:99999/") && !rf_external_link("//a") && !rf_external_link("data:foo"));
  assert(rf_markdown(&d,"![alt](rec:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa) "
    "![spy](https://example.invalid/) [bad](jav&#x61;script:test)",320));
  for(int i=0;i<d.count;i++) assert(!d.runs[i].url && !d.runs[i].image);
  assert(!strcmp(rf_md_copy(&d,0),"alt spy bad"));
  char deep[140]={0};
  for(int i=0;i<65;i++) strcat(deep,"> ");
  strcat(deep,"deep");
  assert(!rf_markdown(&d,deep,320));
  /* transfer.json: the continuation starts just before a multibyte
   * character. The renderer receives the committed complete body. */
  char *large=malloc(2097154);
  assert(large);
  memset(large,'a',65534);
  char *at=large+65534;
  memcpy(at,"日",3); at+=3;
  const char *tail="\n\n### Anchor\n\n| A | B |\n|---|---|\n| 茶 | 500 |\n\n```\n*literal*\n```\n\n[Link](https://example.invalid/continued)\n";
  for (int i=0;i<2300;i++) { strcpy(at,tail); at+=strlen(tail); }
  assert(at-large>262144 && rf_markdown(&d,large,320));
  assert(d.nblocks==9201 && !strcmp(rf_md_copy(&d,9200),"Link"));
  int anchor=d.blocks[4501].row;
  assert(rf_md_reflow(&d,960,&anchor) && anchor==d.blocks[4501].row);
  assert(!strcmp(d.runs[d.count-1].url,"https://example.invalid/continued"));
  memset(large,'x',2097153); large[2097153]=0;
  assert(!rf_markdown(&d,large,320));
  large[2097152]=0;
  assert(rf_markdown(&d,large,320) && strlen(rf_md_copy(&d,0))==2097152);
  free(large);
  assert(!rf_markdown(&d,"\xc0\xaf",320));
  assert(!rf_external_link("https://example.invalid/%zz") &&
         !rf_external_link("https://127.0.0.999/") &&
         !rf_external_link("https://example.invalid/\x7f"));
  assert(rf_markdown(&d,"[a](https://example.invalid/?a=1&amp;b=2) https\\://example\\.invalid/",320));
  assert(!strcmp(d.runs[0].url,"https://example.invalid/?a=1&b=2"));
  for (int i=1;i<d.count;i++) assert(!d.runs[i].url);
  char marks[602];
  marks[0]='e';
  for (int i=0;i<300;i++) memcpy(marks+1+i*2,"́",2);
  marks[601]=0;
  assert(!rf_markdown(&d,marks,320));
  assert(rf_markdown(&d,"Again",320));
  rf_markdown_clear(&d);
}
// @relation(RF-SW-TEST-HELM-DOC-010, RF-SW-TEST-DOC-005, RF-SW-TEST-HELM-DOC-011, RF-SW-TEST-HELM-DOC-013, scope=range_end)

int main(void)
{
  reference();
  flow();
  limits();
  puts("document tests passed");
  return 0;
}
