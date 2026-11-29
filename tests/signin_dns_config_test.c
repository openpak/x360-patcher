#include "../src/signin_dns_config.h"
#include <assert.h>
#include <string.h>
int main(void) {
 uint8_t source[SIGNIN_CONFIG_BYTES],out[SIGNIN_CONFIG_BYTES];
 for(unsigned i=0;i<sizeof(source);i++) source[i]=(uint8_t)i;
 source[0x4c]=0; source[0x4d]=3;
 source[0x168]=0; source[0x169]=0; source[0x16a]=0; source[0x16b]=1;
 assert(signin_dns_config(out,source));
 for(unsigned i=0;i<sizeof(source);i++) if(i!=0x4d && (i<0x60||i>=0x68)) assert(source[i]==out[i]);
 assert(out[0x4d]==(source[0x4d]|8));
 assert((out[0x4d]&4)==(source[0x4d]&4));
 assert(signin_read_be32(out+0x60)==0x91f1e4cf && signin_read_be32(out+0x64)==0x91f1e4cf);
 source[0x4d]=0x17; assert(signin_dns_config(out,source)); assert(out[0x4d]==0x1f);
 source[0x4d]=0; assert(signin_dns_config(out,source)); assert(out[0x4d]==8);
 memset(out,0xa5,sizeof(out)); source[0x4c]=0x10;
 assert(!signin_dns_config(out,source)); for(unsigned i=0;i<sizeof(out);i++) assert(out[i]==0xa5);
 source[0x4c]=0; source[0x168]=0xff;
 assert(!signin_dns_config(out,source)); for(unsigned i=0;i<sizeof(out);i++) assert(out[i]==0xa5);
 return 0;
}
