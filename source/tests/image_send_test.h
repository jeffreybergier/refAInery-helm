// @relation(RF-SWT-HELM-033, scope=line, role=Test)
static void image_sends(void)
{
  char file[]="/tmp/helm-image-XXXXXX";
  int fd=mkstemp(file);
  assert(fd>=0); close(fd);
  assert(!rf_store_open(&db,file) && rf_noc_outbox_init(&db));
  RFNoc n={.origin="images"};
  assert(rf_noc_poll(&n,&db,RF_MESS,"")==RF_CURRENT);
  RFPhoto draft={0};
  assert(rf_photo_lookup(&db,"room",&draft) && draft.allowed && !draft.key);
  assert(!rf_noc_can_queue(&db,RF_MESS,"room"));
  unsigned char *bytes=calloc(1,RF_PHOTO_LIMIT+1);
  assert(bytes);
  const unsigned char png[]={137,80,78,71,13,10,26,10,0,0,0,13,'I','H','D','R',0,0,0,1,0,0,0,1,8,6,0,0,0,31,21,196,137,0,0,0,13,'I','D','A','T',8,215,99,248,207,192,240,31,0,5,0,1,255,114,156,82,103,0,0,0,0,'I','E','N','D',174,66,96,130};
  memcpy(bytes,png,sizeof png);
  assert(!rf_photo_format(bytes,sizeof png-1) && !rf_photo_format(bytes,RF_PHOTO_LIMIT+1));
  assert(rf_photo_format(bytes,sizeof png)==RF_PNG);
  memcpy(bytes+37,"acTL",4); assert(!rf_photo_format(bytes,sizeof png)); memcpy(bytes,png,sizeof png);
  assert(!rf_photo_save(&db,"room",&draft,bytes,RF_PHOTO_LIMIT,RF_PNG,NULL,0,0));
  assert(rf_photo_save(&db,"room",&draft,bytes,sizeof png,RF_PNG,NULL,0,0)!=SQLITE_OK);
  rf_store_close(&db);
  assert(!rf_store_open(&db,file) && rf_noc_outbox_init(&db));
  assert(rf_photo_lookup(&db,"room",&draft) && draft.key && draft.size==RF_PHOTO_LIMIT);
  assert(!sqlite3_exec(db.db,"CREATE TRIGGER stop_photo BEFORE INSERT ON noc_intents BEGIN SELECT RAISE(ABORT,'full'); END",NULL,NULL,NULL));
  assert(!rf_photo_queue(&db,"room",&draft) && !count("SELECT count(*) FROM outbox"));
  assert(!sqlite3_exec(db.db,"DROP TRIGGER stop_photo",NULL,NULL,NULL));
  image_grant=0;
  assert(rf_noc_poll(&n,&db,RF_MESS,"")==RF_CURRENT && !rf_photo_queue(&db,"room",&draft));
  assert(rf_photo_lookup(&db,"room",&draft) && !draft.allowed && draft.key);
  image_grant=1;
  assert(rf_noc_poll(&n,&db,RF_MESS,"")==RF_CURRENT && rf_photo_lookup(&db,"room",&draft));
  assert(rf_photo_queue(&db,"room",&draft) && !rf_photo_queue(&db,"room",&draft));
  assert(!rf_noc_dispatch_current(&n,&db,NULL,NULL,1,0) && !image_posts);
  assert(rf_noc_dispatch_current(&n,&db,NULL,NULL,1,1) && image_posts==1);
  assert(count("SELECT state FROM outbox")==RF_UNKNOWN && !count("SELECT payload IS NOT NULL FROM noc_intents"));
  rf_store_close(&db);
  assert(!rf_store_open(&db,file) && rf_noc_outbox_init(&db));
  image_grant=0;
  assert(rf_noc_poll(&n,&db,RF_MESS,"")==RF_CURRENT);
  assert(!sqlite3_exec(db.db,"UPDATE noc_intents SET checked=0",NULL,NULL,NULL));
  assert(rf_noc_dispatch_current(&n,&db,NULL,NULL,1,1) && image_posts==1 && image_checks==1);
  assert(count("SELECT state FROM outbox")==RF_ACCEPTED && !count("SELECT count(*) FROM photo_bytes"));
  RFSend row; size_t rows=0;
  assert(!rf_store_outbox(&db,RF_MESS,"room",&row,1,&rows) && rows==1 && row.photo && !*row.text);
  assert(!rf_store_entry(&db,RF_MESS,"room","$image",1,"self","Photo"));
  assert(!rf_store_outbox(&db,RF_MESS,"room",&row,1,&rows) && !rows);
  /* Known pending server work never becomes replayable, even if a
   * subsequent status request says not found. Expiry releases ownership. */
  image_grant=1;
  assert(rf_noc_poll(&n,&db,RF_MESS,"")==RF_CURRENT);
  assert(rf_photo_lookup(&db,"room",&draft) && draft.allowed && !draft.key);
  assert(!rf_photo_save(&db,"room",&draft,bytes,sizeof png,RF_PNG,NULL,0,0));
  assert(rf_photo_lookup(&db,"room",&draft) && rf_photo_queue(&db,"room",&draft));
  assert(rf_noc_dispatch_current(&n,&db,NULL,NULL,1,1) && image_posts==2);
  image_status="pending";
  for (image_missing=0;image_missing<2;image_missing++) {
    assert(!sqlite3_exec(db.db,"UPDATE noc_intents SET checked=0",NULL,NULL,NULL));
    assert(rf_noc_dispatch_current(&n,&db,NULL,NULL,1,1) && image_posts==2);
    assert(count("SELECT count(*) FROM outbox WHERE state=2")==1);
  }
  assert(!sqlite3_exec(db.db,"UPDATE outbox SET created=1 WHERE state=2",NULL,NULL,NULL));
  assert(!rf_noc_dispatch_current(&n,&db,NULL,NULL,1,1) && !count("SELECT count(*) FROM photo_bytes"));
  assert(count("SELECT count(*) FROM outbox WHERE state=4")==1);
  assert(!rf_store_outbox(&db,RF_MESS,"room",&row,1,&rows) && rows==1 && row.status==RF_FAILED);
  assert(!rf_noc_failed_send(&db,RF_MESS,"room",row.operation,0));
  assert(rf_noc_failed_send(&db,RF_MESS,"room",row.operation,1));
  for (int i=0;i<3;i++) {
    assert(rf_photo_lookup(&db,"room",&draft) && !draft.key);
    assert(!rf_photo_save(&db,"room",&draft,bytes,sizeof png,RF_PNG,NULL,0,0));
    assert(rf_photo_lookup(&db,"room",&draft) && rf_photo_queue(&db,"room",&draft));
    image_response=i ? 422 : 413;
    if (i==2) {
      image_grant=0;
      assert(rf_noc_poll(&n,&db,RF_MESS,"")==RF_CURRENT);
    }
    assert(rf_noc_dispatch_current(&n,&db,NULL,NULL,1,1));
    assert(!rf_store_outbox(&db,RF_MESS,"room",&row,1,&rows) && rows==1 && row.status==RF_FAILED);
    assert(rf_noc_failed_send(&db,RF_MESS,"room",row.operation,1));
    assert(!count("SELECT count(*) FROM photo_bytes"));
  }
  assert(image_posts==4);
  image_grant=1;
  assert(rf_noc_poll(&n,&db,RF_MESS,"")==RF_CURRENT);
  for (int i=0;i<4;i++) {
    assert(rf_photo_lookup(&db,"room",&draft) && !draft.key);
    assert(!rf_photo_save(&db,"room",&draft,bytes,RF_PHOTO_LIMIT,RF_PNG,NULL,0,0));
    assert(rf_photo_lookup(&db,"room",&draft) && rf_photo_queue(&db,"room",&draft));
  }
  assert(rf_photo_lookup(&db,"room",&draft) && !draft.key);
  assert(rf_photo_save(&db,"room",&draft,bytes,sizeof png,RF_PNG,NULL,0,0)==SQLITE_FULL);
  assert(count("SELECT count(*) FROM photo_bytes")==4);
  free(bytes); rf_store_close(&db); unlink(file);
}
