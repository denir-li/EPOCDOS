/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* 在 armsim 裡跑的無作業系統程式：開機、送按鍵、量測 / the bare program armsim runs: boot, keys, measure */
#include <string.h>
#include "host.h"
#include "hostfs.h"
static u32 sw1(u32 a,void*b,u32 c,u32 d){register u32 r0 asm("r0")=a;register void*r1 asm("r1")=b;register u32 r2 asm("r2")=c;register u32 r3 asm("r3")=d;asm volatile("swi 1":"+r"(r0):"r"(r1),"r"(r2),"r"(r3):"memory");return r0;}
#define SW(n,name) static u32 name(u32 a,u32 b){register u32 r0 asm("r0")=a;register u32 r1 asm("r1")=b;asm volatile("swi " #n:"+r"(r0):"r"(r1):"memory");return r0;}
SW(2,on) SW(3,arg) SW(4,key) SW(5,dump) SW(0,done)
static u8 mem[CPU_MEM+16]; static Cpu c; static Host h; static TextPage pg; static u32 T;
extern const u8 bios_data[]; extern const u32 bios_len; extern const u8 font_data[];
u32 host_disk(Host*x,int d,int w,u32 s,u8*b,u32 n){return d==1&&sw1(s,b,n,w)?n&255:0;}
void host_rtc(Host*x,u8*t){u32 ms=c.total/T;memset(t,0,38);t[0]=ms/1000%60;t[4]=ms/60000;t[12]=25;t[16]=11;t[20]=126;t[36]=ms%1000;t[37]=ms%1000>>8;}
static void go(u32 n){u32 s=c.total;while(c.total-s<n){hc_pump(&h);cpu_run(&c,4000);}}
void _start(void){u32 n,k;T=800;cpu_init(&c,mem,&h);tp_init(&pg);hc_init(&h,&c,&pg);hc_boot(&h,bios_data,bios_len);vid_font(&h,font_data);
 if(arg(2,0)){go(500000);on(1,0);go(arg(1,0));on(0,0);done(c.total,0);} go(9000000); while((k=key(0,0))){ if(k=='~')go(400000); else if(k=='^'){u32 a=key(0,0),b=key(0,0);a=a>'9'?a-'A'+10:a-'0';b=b>'9'?b-'A'+10:b-'0';hc_scan(&h,a*16+b,1);hc_scan(&h,a*16+b,2);go(400000);} else {hc_key(&h,k=='|'?0x1C0D:k);go(k==124?0:100000);} }
 go(arg(0,0)); n=c.total; on(1,0); go(arg(1,0)); on(0,0); dump((u32)mem+0xB8000,16384); done(c.total-n,0);for(;;);}
void*memcpy(void*d,const void*s,unsigned n){u8*a=d;const u8*b=s;if(!(((u32)a|(u32)b)&3))for(;n>=4;n-=4,a+=4,b+=4)*(u32*)a=*(const u32*)b;while(n--)*a++=*b++;return d;}
void*memmove(void*d,const void*s,unsigned n){u8*a=d;const u8*b=s;if(a<=b||a>=b+n)return memcpy(d,s,n);while(n--)a[n]=b[n];return d;}
void*memset(void*d,int v,unsigned n){u8*a=d;while(n--)*a++=v;return d;}
int memcmp(const void*x,const void*y,unsigned n){const u8*a=x,*b=y;while(n--){if(*a!=*b)return*a-*b;a++;b++;}return 0;}
unsigned strlen(const char*s){unsigned n=0;while(s[n])n++;return n;}
char*strcpy(char*d,const char*s){char*r=d;while((*d++=*s++));return r;}
int strcmp(const char*a,const char*b){while(*a&&*a==*b)a++,b++;return*(u8*)a-*(u8*)b;}
char*strchr(const char*s,int c){for(;;s++){if(*s==(char)c)return(char*)s;if(!*s)return 0;}}
int raise(int s){for(;;);}
unsigned __udivsi3(unsigned a,unsigned b){unsigned q=0,k=1;if(!b)return 0;while(b<a&&!(b>>31)){b<<=1;k<<=1;}while(k){if(a>=b){a-=b;q|=k;}b>>=1;k>>=1;}return q;}
unsigned long long __aeabi_uidivmod(unsigned a,unsigned b){unsigned q=__udivsi3(a,b);return q|(unsigned long long)(a-q*b)<<32;}
unsigned __aeabi_uidiv(unsigned a,unsigned b){return __udivsi3(a,b);}
int __divsi3(int a,int b){unsigned q=__udivsi3(a<0?-a:a,b<0?-b:b);return (a^b)<0?-q:q;}
int __aeabi_idiv(int a,int b){return __divsi3(a,b);}
unsigned long long __aeabi_idivmod(int a,int b){int q=__divsi3(a,b);return (unsigned)q|(unsigned long long)(unsigned)(a-q*b)<<32;}
