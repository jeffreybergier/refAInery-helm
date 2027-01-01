/* Worker-only mail mutations. A queue request carries ONLY the reviewed token;
 * these operations never enter the retryable chat outbox. */
static int mail_payload(cJSON *root,const RFMailJob *job)
{
  const RFMailQuery *q=&job->target;
  const RFMailDraft *d=&job->draft;
  if (job->op==MAIL_QUEUE)
    return job->token[0] && cJSON_AddStringToObject(root,"action","queue") &&
      cJSON_AddStringToObject(root,"token",job->token);
  if (!q->account[0] || !q->folder[0] || !q->key[0] || !cJSON_AddStringToObject(root,"account",q->account)) return 0;
  cJSON *source=root;
  if (job->op==MAIL_DRAFT || job->op==MAIL_REVIEW)
    source=cJSON_AddObjectToObject(root,d->forward ? "forward" : "reply");
  if (!source || !cJSON_AddStringToObject(source,"mailbox",q->folder) || !cJSON_AddStringToObject(source,"id",q->key)) return 0;
  switch (job->op) {
    case MAIL_SEEN: return cJSON_AddStringToObject(root,"action","flag") &&
      cJSON_AddStringToObject(root,"flag","seen") && cJSON_AddBoolToObject(root,"value",job->seen);
    case MAIL_TRASH: case MAIL_ARCHIVE: return cJSON_AddStringToObject(root,"action","move") &&
      cJSON_AddStringToObject(root,"role",job->op==MAIL_TRASH ? "trash" : "archive");
    case MAIL_DRAFT: return cJSON_AddStringToObject(root,"action","draft")!=NULL;
    case MAIL_REVIEW: {
      char *body=sqlite3_mprintf("%s%s%s",d->fields[MAIL_BODY],d->quote[0] ? "\n\n" : "",d->quote);
      int ok=body && strlen(body)<=10000 && cJSON_AddStringToObject(root,"action","review") &&
        cJSON_AddStringToObject(root,"to",d->fields[MAIL_TO]) && cJSON_AddStringToObject(root,"cc","") &&
        cJSON_AddStringToObject(root,"bcc","") && cJSON_AddStringToObject(root,"subject",d->fields[MAIL_SUBJECT]) &&
        cJSON_AddStringToObject(root,"body",body);
      sqlite3_free(body);
      return ok;
    }
    default: return 0;
  }
}

static int mail_template(RFMailDraft *d,const cJSON *doc)
{
  const cJSON *to=get(doc,"to"), *row;
  const char *subject=str(doc,"subject"), *body=str(doc,"body");
  if (!subject || !body || !cJSON_IsArray(to) || strlen(subject)>500 || strlen(body)>=sizeof d->quote ||
      cJSON_GetArraySize(get(doc,"cc")) || cJSON_GetArraySize(get(doc,"bcc"))) return 0;
  size_t n=0;
  cJSON_ArrayForEach(row,to) {
    const char *email=str_or(row,"email");
    if (!*email || n+strlen(email)+2>1500) return 0;
    if (n) d->fields[MAIL_TO][n++]=',';
    memcpy(d->fields[MAIL_TO]+n,email,strlen(email)+1);
    n+=strlen(email);
  }
  memcpy(d->fields[MAIL_SUBJECT],subject,strlen(subject)+1);
  /* Never truncate a forwarded original to fit the compact editor. */
  if (d->forward || strlen(body)>3000) memcpy(d->quote,body,strlen(body)+1);
  else memcpy(d->fields[MAIL_BODY],body,strlen(body)+1);
  return 1;
}

/* Never truncate a canonical review to fit a UI field. */
static int mail_preview(RFMailJob *job,const cJSON *doc)
{
  const cJSON *p=get(doc,"preview"), *parts=get(p,"attachments"), *row;
  const char *token=str_or(doc,"token"), *from=str_or(get(p,"from"),"email");
  if (!*token || strlen(token)>=sizeof job->token || !*from || !str(p,"subject") || !str(p,"body") ||
      !cJSON_IsArray(parts) || !cJSON_GetArraySize(get(p,"to"))) return 0;
  sqlite3_str *s=sqlite3_str_new(NULL);
  sqlite3_str_appendf(s,"From: %s\n",from);
  const char *keys[]={"to","cc","bcc"}, *names[]={"To","Cc","Bcc"};
  int valid=1;
  for (int i=0;i<3;++i) {
    const cJSON *rows=get(p,keys[i]);
    if (!cJSON_IsArray(rows)) valid=0;
    cJSON_ArrayForEach(row,rows) {
      const char *address=str_or(row,"email");
      if (!*address) valid=0;
      sqlite3_str_appendf(s,"%s: %s\n",names[i],address);
    }
  }
  cJSON_ArrayForEach(row,parts) {
    if (!str(row,"name") || !cJSON_IsNumber(get(row,"size"))) valid=0;
    sqlite3_str_appendf(s,"Attachment: %s (%d bytes)\n",str_or(row,"name"),get(row,"size") ? get(row,"size")->valueint : 0);
  }
  sqlite3_str_appendf(s,"Subject: %s\n\n%s",str(p,"subject"),str(p,"body"));
  char *text=sqlite3_str_finish(s);
  if (!text || strlen(text)>=sizeof job->preview) valid=0;
  if (valid) {
    memcpy(job->preview,text,strlen(text)+1);
    memcpy(job->token,token,strlen(token)+1);
  }
  sqlite3_free(text);
  return valid;
}

static void mail_attachment(const RFNoc *noc,RFMailJob *job)
{
  const RFMailQuery *q=&job->target;
  char a[3*RF_ID_SIZE],f[3*RF_ID_SIZE],id[3*RF_ID_SIZE],part[3*sizeof job->part];
  job->error="Attachment unavailable";
  if (!*q->account || !*q->folder || !*q->key || !*job->part || !encode(a,sizeof a,q->account) ||
      !encode(f,sizeof f,q->folder) || !encode(id,sizeof id,q->key) || !encode(part,sizeof part,job->part)) return;
  char *path=sqlite3_mprintf("/api/mess/mail/attachment?account=%s&mailbox=%s&id=%s&part=%s",a,f,id,part);
  RFResponse r={0};
  int ok=path && rf_noc_request(noc,path,NULL,&r);
  sqlite3_free(path);
  if (r.status==401 || r.status==403) job->error="Attachment access denied";
  else if (r.status==404) job->error="Attachment no longer available";
  else if (r.status==413 || r.length>RF_MAIL_TRANSFER) job->error="Attachment exceeds 25 MiB";
  else if (!ok) job->error="Offline · reconnect and retry";
  else if (r.status==200 && (!r.length || r.data)) {
    job->data=(unsigned char *)r.data;
    r.data=NULL;
    job->length=r.length;
    job->error=NULL;
  }
  rf_noc_response_free(&r);
}

void rf_noc_mail_action(const RFNoc *noc,RFStore *db,RFMailJob *job)
{
  job->ok=job->queued=job->expired=0;
  if (job->op==MAIL_ATTACHMENT) { mail_attachment(noc,job); return; }
  cJSON *root=cJSON_CreateObject();
  char *wire=root && mail_payload(root,job) ? cJSON_PrintUnformatted(root) : NULL;
  cJSON_Delete(root);
  if (!wire) return;
  RFResponse r={0};
  int ok=rf_noc_request_kind(noc,"/api/mess/mail","mess-mail",wire,&r);
  cJSON_free(wire);
  cJSON *doc=ok && r.status==200 && r.data && !memchr(r.data,0,r.length) ? cJSON_ParseWithOpts(r.data,NULL,1) : NULL;
  job->expired=ok && r.status==404 && job->op==MAIL_QUEUE;
  if (doc) {
    if (job->op==MAIL_DRAFT) job->ok=mail_template(&job->draft,doc);
    else if (job->op==MAIL_REVIEW) job->ok=mail_preview(job,doc);
    else {
      job->queued=!strcmp(str_or(doc,"status"),"queued");
      job->ok=job->queued || (job->op!=MAIL_QUEUE && !strcmp(str_or(doc,"status"),"applied"));
      if (job->ok && job->op!=MAIL_QUEUE) {
        /* Bridge the server's two-minute catalog cache without changing immutable pages. */
        const RFMailQuery *q=&job->target;
        (void)mail_sql(db,"INSERT OR REPLACE INTO mail_ack SELECT k,id,%d,strftime('%%s','now')+180 "
          "FROM mail_pages JOIN mail_items ON page=k WHERE a=%Q AND f=%Q AND id=%Q",
          job->op==MAIL_SEEN ? job->seen : 2,q->account,q->folder,q->key);
      }
    }
  }
  cJSON_Delete(doc);
  rf_noc_response_free(&r);
}
