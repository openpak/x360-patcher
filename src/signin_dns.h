/* Runtime configuration approach from Xbox360AutoDNS (MIT), see
 * third_party/Xbox360AutoDNS-LICENSE. No stored network settings are saved. */
#include "signin_dns_config.h"
static uint8_t dns_original[SIGNIN_CONFIG_BYTES] __attribute__((aligned(16)));
static uint8_t dns_runtime[SIGNIN_CONFIG_BYTES] __attribute__((aligned(16)));
static int (*dns_startup)(uint32_t, const uint8_t *);
static int (*dns_load)(uint32_t, void *, uint32_t, uint32_t);
static int (*dns_configure)(uint32_t, void *, uint32_t);
static uint32_t (*dns_address)(uint32_t, void *);
static int (*dns_lookup)(uint32_t, const char *, HANDLE, XNDNS **);
static int (*dns_release)(uint32_t, XNDNS *);
static int dns_changed;
static void dns_pause(void)
{ const int64_t delay=-5000000; (void)KeDelayExecutionThread(0,0,&delay); }
static int dns_wait_address(void)
{
 uint8_t address[36] __attribute__((aligned(16)));
 for(unsigned attempt=0;attempt<60;attempt++) {
  for(unsigned i=0;i<sizeof(address);i++) address[i]=0;
  uint32_t flags=dns_address(2,address);
  if ((flags & 0xc) && !(flags & 1) && signin_read_be32(address)) {
   record("runtime network address",signin_read_be32(address)); return 1;
  }
  dns_pause();
 }
 return 0;
}
static int dns_check_name(const char *name, uint32_t expected)
{
 XNDNS *result=NULL;
 int status=dns_lookup(2,name,0,&result);
 record(name,(uint32_t)status);
 if (status || !result) return 0;
 /* A pending result remains owned by XAM; do not release it early. */
 volatile XNDNS *pending=result;
 for(unsigned attempt=0;attempt<20 && pending->status==10036;attempt++) dns_pause();
 int valid=pending->status==0 && pending->count>0 && pending->count<=XNET_DNS_ADDRESSES;
 record("runtime DNS completion",(uint32_t)pending->status);
 if(valid) for(unsigned i=0;i<pending->count;i++) valid &= pending->addresses[i]==expected;
 if(pending->count && pending->count<=XNET_DNS_ADDRESSES) record("runtime DNS first answer",pending->addresses[0]);
 if(pending->status!=10036) (void)dns_release(2,result);
 return valid;
}
static int restore_runtime_dns(void)
{
 if(!dns_changed) return 1;
 record("runtime DNS rollback request",(uint32_t)dns_configure(2,dns_original,0));
 int ready=dns_wait_address();
 record("runtime DNS rollback address ready",ready);
 dns_changed=0;
 return ready;
}
static int setup_runtime_dns(void)
{
 HANDLE module=0;
 if(XexGetModuleHandle("xam.xex",&module)||!module) return 0;
 struct {uint32_t ordinal; void **destination;} exports[]={
  {51,(void **)&dns_startup},{73,(void **)&dns_address},
  {101,(void **)&dns_load},{104,(void **)&dns_configure},
  {67,(void **)&dns_lookup},{68,(void **)&dns_release}
 };
 for(unsigned i=0;i<sizeof(exports)/sizeof(exports[0]);i++)
  if(XexGetProcedureAddress(module,exports[i].ordinal,exports[i].destination)||!*exports[i].destination) return 0;
 uint8_t params[13]; for(unsigned i=0;i<13;i++) params[i]=0; params[0]=13;
 int status=dns_startup(2,params); record("runtime DNS XNet startup",(uint32_t)status);
 if(status||!dns_wait_address()) return 0;
 int loaded=dns_load(2,dns_original,0,0);
 record("runtime DNS config load",(uint32_t)loaded);
 if(loaded!=1 || !signin_dns_config(dns_runtime,dns_original)) {
  record("runtime DNS config validation failed",0); return 0;
 }
 record("runtime DNS config flags",(uint32_t)dns_original[0x4c]<<8|dns_original[0x4d]);
 record("runtime DNS applied flags",(uint32_t)dns_runtime[0x4c]<<8|dns_runtime[0x4d]);
 record("runtime DNS previous primary",signin_read_be32(dns_original+0x60));
 dns_changed=1;
 record("runtime DNS configure result",(uint32_t)dns_configure(2,dns_runtime,0));
 /* Allow the asynchronous reconfiguration to begin before checking readiness. */
 for(unsigned i=0;i<6;i++) dns_pause();
 int valid=dns_wait_address();
 if(valid) valid=dns_check_name("xemacs.xboxlive.com",0x91f1e4cfu);
 if(valid) valid=dns_check_name("xeas.xboxlive.com",0x91f1e4cfu);
 if(valid) valid=dns_check_name("xetgs.xboxlive.com",0x91f1e4cfu);
 if(valid) valid=dns_check_name("nexus.passport.com",0x91f1c713u);
 record("runtime OpenPak routing verified",valid);
 if(!valid) (void)restore_runtime_dns();
 return valid;
}
