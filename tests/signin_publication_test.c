#include "../src/signin_publication.h"
#include <assert.h>
#include <string.h>
static uint32_t entries[2][4], relays[2][4];
static SigninPublication sites[2];
static int calls, fail_at, race;
static int flush(void) {
 calls++;
 if (race && calls == 1) entries[1][0] = 0xdeadbeef;
 return calls != fail_at;
}
static void reset(void) {
 memset(entries,0,sizeof(entries)); memset(relays,0,sizeof(relays));
 calls = fail_at = race = 0;
 for (unsigned i=0;i<2;i++) {
  sites[i].entry=entries[i]; sites[i].relay=relays[i]; sites[i].branch=0x48000010+i*4;
  for(unsigned j=0;j<4;j++) {
   sites[i].original[j]=entries[i][j]=0x1000+i*16+j;
   sites[i].replacement[j]=0x2000+i*16+j;
  }
 }
}
int main(void) {
 reset(); assert(signin_publish_pair(sites,flush)); assert(calls==2);
 assert(entries[0][0]==sites[0].branch && entries[1][0]==sites[1].branch);
 assert(signin_unpublish_pair(sites,flush));
 for(unsigned i=0;i<2;i++) for(unsigned j=0;j<4;j++) {
  assert(entries[i][j]==sites[i].original[j]);
  assert(relays[i][j]==sites[i].replacement[j]);
 }
 reset(); relays[1][3]=7; assert(!signin_publish_pair(sites,flush)); assert(!calls && !relays[0][0]);
 reset(); entries[1][2]=7; assert(!signin_publish_pair(sites,flush)); assert(!calls && !relays[0][0]);
 reset(); fail_at=1; assert(!signin_publish_pair(sites,flush)); assert(entries[0][0]==sites[0].original[0]);
 reset(); fail_at=2; assert(!signin_publish_pair(sites,flush)); assert(calls==3);
 assert(entries[0][0]==sites[0].original[0] && entries[1][0]==sites[1].original[0]);
 reset(); race=1; assert(!signin_publish_pair(sites,flush));
 assert(entries[0][0]==sites[0].original[0] && entries[1][0]==0xdeadbeef);
 assert(!signin_unpublish_pair(sites,flush)); assert(entries[1][0]==0xdeadbeef);
 return 0;
}
