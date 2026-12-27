#ifndef RF_MAIL_H
#define RF_MAIL_H
#include "store.h"

typedef enum { CHAT_LIST, MESS_MENU, MAIL_ACCOUNTS, MAIL_FOLDERS, MAIL_LIST, MAIL_READ } RFWorkspace;
typedef struct {
  RFWorkspace kind;
  char account[RF_ID_SIZE], folder[RF_ID_SIZE], key[RF_ID_SIZE];
} RFMailQuery;
typedef struct {
  char id[RF_ID_SIZE], title[RF_TITLE_SIZE], subtitle[RF_TITLE_SIZE];
  int unread, folder_rank, source_index;
} RFMailRow;
enum { MAIL_LINE_HEIGHT = 24 };
typedef struct {
  char *text;
  unsigned *lines;
  size_t capacity, meta, body;
  int width;
} RFMailDocument;
typedef struct {
  RFMailDocument document;
  RFMailQuery query;
  RFMailRow *rows;
  int count, capacity, loading;
  unsigned revision;
  char page[RF_ID_SIZE];
  char next[RF_ID_SIZE], folder_name[RF_TITLE_SIZE];
  const char *status;
} RFMailView;
#endif
