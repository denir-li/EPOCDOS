/* SPDX-License-Identifier: Apache-2.0 OR BSD-2-Clause-Patent */
/* 在沒有實機時估算快取影響：ARMv4 模擬器，計 ARM7 週期，加上 8 KB、4 路、每線 16 位元組的共用快取
   （讀取才配置、write-through、隨機替換）和 4 筆的寫入緩衝。沒有模擬 TLB、LCD DMA、EPOC 核心。
   Estimates cache effects without the hardware: an ARMv4 simulator counting ARM7 cycles with a unified 8 KB, 4-way,
   16-byte-line cache (read allocate, write-through, random replacement) and a 4-entry write buffer.  No TLB, LCD DMA or EPOC.
   用法 / usage: armsim ELF 磁片 image 略過 skip 量測 measure 0 "按鍵 keys，| = Enter"
   環境變數 / environment: PEN 失誤週期 miss penalty (20)，WC 每次寫入 cycles per write (5)，NOC=1 沒有快取成本 no cache cost，
   HIST=檔 每條線的失誤數 misses per line，DUMP=檔 結束時的畫面記憶體 video RAM at the end，SLOWPC=cpu86_slow 的位址 列出退回 C 的指令 lists opcodes that went to C */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
typedef unsigned long long ull; typedef uint32_t u; typedef uint8_t b8;
#define MS (32u<<20)
static b8 *M; static u R[16], N,Z,C,V; static ull cyc, stall_i, stall_d, stall_w, ins, mi, md, nw, ni;
static u lineb=16, sets=128, ways=4, PEN=20, WCOST=5, on; static u tag[8192]; static unsigned long long wbuf; /* 緩衝區排空的時刻 */
static u rs=12345; static u *hist_i, *hist_d,*hist_n; static ull perpc_dummy;
static u rnd(){rs^=rs<<13;rs^=rs>>17;rs^=rs<<5;return rs;}
static int look(u a){u l=a/lineb,s=l%sets,i;u*t=tag+s*ways;for(i=0;i<ways;i++)if(t[i]==l+1)return 1;
 for(i=0;i<ways;i++)if(!t[i]){t[i]=l+1;return 0;} t[rnd()%ways]=l+1;return 0;}
static u fbase,fend;
static void miss(ull*st){ull now=cyc; if(wbuf>now){cyc=wbuf;} cyc+=PEN; *st+=cyc-now;}
static u*tr,ntr,mtr,lastl;static void T(u a){a>>=4;if(tr&&ntr<mtr&&a!=lastl){tr[ntr++]=a;lastl=a;}}
static void fi(u a){if(!on)return; ni++; hist_n[a>>4]++; if(tr)T(a); if(!look(a)){mi++;hist_i[a>>4]++;miss(&stall_i);}}
static void rd(u a){if(!on)return; if(tr)T(a); if(!look(a)){md++;hist_d[a>>4]++;miss(&stall_d);}}
static void wr(u a){if(!on)return; nw++; if(wbuf<cyc)wbuf=cyc; wbuf+=WCOST; if(wbuf>cyc+4*WCOST){stall_w+=wbuf-cyc-4*WCOST;cyc=wbuf-4*WCOST;}}
#define W(a) (*(u*)(M+(a)))
static void bad(const char*s,u i){fprintf(stderr,"%s %08x at %08x lr %08x\n",s,i,R[15],R[14]);exit(1);}
static b8 *disk; static u diskn; static const char*keys;
int main(int ac,char**av){
 M=calloc(1,MS+16); hist_i=calloc(MS>>4,4); hist_d=calloc(MS>>4,4);hist_n=calloc(MS>>4,4);
 FILE*f=fopen(av[1],"rb"); static b8 el[4<<20]; fread(el,1,sizeof el,f); fclose(f);
 u ph=*(u*)(el+28),pn=*(uint16_t*)(el+44),i; for(i=0;i<pn;i++){u*p=(u*)(el+ph+i*32); if(p[0]==1)memcpy(M+p[2],el+p[1],p[4]);}
 R[15]=*(u*)(el+24); R[13]=MS-64;
 f=fopen(av[2],"rb"); disk=malloc(1474560); diskn=fread(disk,1,1474560,f); fclose(f);
 u args[4]={0}; for(i=0;i<3&&3+i<ac;i++)args[i]=strtoul(av[3+i],0,0); keys=ac>6?av[6]:"";
 if(getenv("TR")){mtr=atoi(getenv("TRN"));tr=malloc(mtr*4);} if(getenv("FA")){sets=1;ways=512;} if(getenv("BIG")){sets=1024;} if(getenv("PEN"))PEN=atoi(getenv("PEN")); if(getenv("WC"))WCOST=atoi(getenv("WC")); if(getenv("NOC")){PEN=0;WCOST=0;}
 static u sh[65536];u spc=getenv("SLOWPC")?strtoul(getenv("SLOWPC"),0,16):1;
 for(;;){ u pc=R[15], op=W(pc), cd=op>>28, t; R[15]=pc+4; if(pc>=MS)bad("pc",pc); ins++; if(pc==spc&&on){u q=W(R[0]+100);sh[M[q]|M[q+1]<<8]++;} fi(pc); cyc++;
  if(cd!=14){ int ok; switch(cd){case 0:ok=Z;break;case 1:ok=!Z;break;case 2:ok=C;break;case 3:ok=!C;break;case 4:ok=N;break;case 5:ok=!N;break;case 6:ok=V;break;case 7:ok=!V;break;
   case 8:ok=C&&!Z;break;case 9:ok=!C||Z;break;case 10:ok=N==V;break;case 11:ok=N!=V;break;case 12:ok=!Z&&N==V;break;case 13:ok=Z||N!=V;break;default:bad("cond",op);ok=0;}
   if(!ok)continue; }
#define RR(n) ((n)==15?pc+8:R[n])
  switch(op>>25&7){
  case 0: case 1:
   if(!(op>>25&1) && (op&0x90)==0x90){ /* mul / halfword */
    if((op&0x60)==0){ if((op>>23&3)==0){ u r=R[op&15]*R[op>>8&15]; if(op>>21&1)r+=R[op>>12&15]; R[op>>16&15]=r; if(op>>20&1){N=r>>31;Z=!r;} t=R[op>>8&15]; cyc+=t<256||t>=0xffffff00?1:t<65536?2:t<(1u<<24)?3:4; continue;}
      if((op>>23&3)==1){ unsigned long long r=op>>22&1?(unsigned long long)((long long)(int)R[op&15]*(int)R[op>>8&15]):(unsigned long long)R[op&15]*R[op>>8&15]; if(op>>21&1)r+=(unsigned long long)R[op>>16&15]<<32|R[op>>12&15]; R[op>>12&15]=r;R[op>>16&15]=r>>32; if(op>>20&1){N=r>>63;Z=!r;} cyc+=5;continue;}
      bad("swp",op);}
    { u rn=op>>16&15,rdn=op>>12&15,o=op>>22&1?(op>>4&0xF0|op&15):R[op&15],a=RR(rn),e=op>>23&1?a+o:a-o,q=op>>24&1?e:a; if(q>=MS)bad("haddr",q);
      if(op>>20&1){rd(q);cyc+=2; switch(op>>5&3){case 1:t=*(uint16_t*)(M+q);break;case 2:t=(int)(int8_t)M[q];break;default:t=(int)*(int16_t*)(M+q);} if(!(op>>24&1)||op>>21&1)R[rn]=e; R[rdn]=t;}
      else{wr(q);cyc+=1;*(uint16_t*)(M+q)=R[rdn]; if(!(op>>24&1)||op>>21&1)R[rn]=e;} continue;}
   }
   if((op&0x0ffffff0)==0x012fff10){R[15]=R[op&15];if(R[15]&1)bad("thumb",op);cyc+=2;continue;}
   if((op&0x0fbf0fff)==0x010f0000){R[op>>12&15]=N<<31|Z<<30|C<<29|V<<28|0x10;continue;}
   if((op&0x0db0f000)==0x0120f000){t=op>>25&1?(op&255)>>(op>>7&30)|(op&255)<<(32-(op>>7&30)):R[op&15];N=t>>31;Z=t>>30&1;C=t>>29&1;V=t>>28&1;continue;}
   { u b,sc=C,a=RR(op>>16&15),d=op>>12&15,o=op>>21&15,s=op>>20&1,r;
     if(op>>25&1){u k=op>>7&30;b=op&255;if(k){b=b>>k|b<<(32-k);sc=b>>31;}}
     else{u k,v=RR(op&15);int rg=op>>4&1; if(rg){k=R[op>>8&15]&255;cyc++;}else k=op>>7&31;
      switch(op>>5&3){
      case 0: if(k){sc=k<=32?v>>(32-k)&1:0;v=k<32?v<<k:0;}break;
      case 1: if(!rg&&!k)k=32; if(k){sc=k<=32?v>>(k-1)&1:0;v=k<32?v>>k:0;}break;
      case 2: if(!rg&&!k)k=32; if(k){if(k>=32){sc=v>>31;v=sc?~0u:0;}else{sc=v>>(k-1)&1;v=(int)v>>k;}}break;
      case 3: if(!rg&&!k){u n=v&1;v=v>>1|C<<31;sc=n;}else if(k){k&=31;if(k)v=v>>k|v<<(32-k);sc=v>>31;}break;}
      b=v;}
     #define ADDF(x,y,c) {ull q=(ull)(x)+(y)+(c);r=q;if(s){C=q>>32;V=(~((x)^(y))&((x)^r))>>31;}}
     #define LOGF if(s)C=sc;
     ull dummy; (void)dummy; int w=1;
     switch(o){case 0:r=a&b;LOGF break;case 1:r=a^b;LOGF break;case 2:ADDF(a,~b,1)break;case 3:ADDF(b,~a,1)break;case 4:ADDF(a,b,0)break;case 5:{u c=C;ADDF(a,b,c)}break;case 6:{u c=C;ADDF(a,~b,c)}break;case 7:{u c=C;ADDF(b,~a,c)}break;
      case 8:r=a&b;LOGF w=0;break;case 9:r=a^b;LOGF w=0;break;case 10:ADDF(a,~b,1)w=0;break;case 11:ADDF(a,b,0)w=0;break;case 12:r=a|b;LOGF break;case 13:r=b;LOGF break;case 14:r=a&~b;LOGF break;default:r=~b;LOGF}
     if(s){N=r>>31;Z=!r;} if(w){R[d]=r;if(d==15){cyc+=2;R[15]&=~3u;}} continue;}
  case 2: case 3:{ u rn=op>>16&15,d=op>>12&15,o,a=RR(rn),e,q; if(op>>25&1){u k=op>>7&31,v=R[op&15];switch(op>>5&3){case 0:v<<=k;break;case 1:v=k?v>>k:0;break;case 2:v=(int)v>>(k?k:31);break;default:v=v>>k|v<<(32-k);}o=v;}else o=op&4095;
     e=op>>23&1?a+o:a-o;q=op>>24&1?e:a; if(q>=MS)bad("addr",q);
     if(op>>20&1){rd(q);cyc+=2; if(op>>22&1)t=M[q];else{t=W(q&~3u);if(q&3)t=t>>8*(q&3)|t<<(32-8*(q&3));} if(!(op>>24&1)||op>>21&1)R[rn]=e; R[d]=t;if(d==15)cyc+=2;}
     else{wr(q);cyc+=1; if(op>>22&1)M[q]=RR(d);else W(q&~3u)=RR(d); if(!(op>>24&1)||op>>21&1)R[rn]=e;} continue;}
  case 4:{ u rn=op>>16&15,n=__builtin_popcount(op&0xffff),a=R[rn],k,q=op>>23&1?a:a-4*n; if(op>>23&1?op>>24&1:!(op>>24&1))q+=4; u nb=op>>23&1?a+4*n:a-4*n;
     if(op>>20&1){ if(op>>21&1)R[rn]=nb; cyc+=n+1; for(k=0;k<16;k++)if(op>>k&1){rd(q);R[k]=W(q);q+=4;} if(op>>15&1)cyc+=2; R[15]&=~1u;}
     else{cyc+=n; for(k=0;k<16;k++)if(op>>k&1){wr(q);W(q)=RR(k);q+=4;} if(op>>21&1)R[rn]=nb;} continue;}
  case 5: if(op>>24&1)R[14]=pc+4; R[15]=pc+8+((int)(op<<8)>>6); cyc+=2; continue;
  case 7: switch(op&0xffffff){
     case 1: /* 磁碟：r0=磁區 r1=緩衝 r2=位元組 r3=寫 */ if(R[0]*512+R[2]>diskn){R[0]=0;break;} if(R[3])memcpy(disk+R[0]*512,M+R[1],R[2]);else memcpy(M+R[1],disk+R[0]*512,R[2]); R[0]=1; break;
     case 2: on=R[0]; if(on){cyc=stall_i=stall_d=stall_w=ins=mi=md=nw=ni=wbuf=0;} break;
     case 3: R[0]=args[R[0]]; break;
     case 4: R[0]=*keys?(b8)*keys++:0; break;
     case 5: { FILE*o=getenv("DUMP")?fopen(getenv("DUMP"),"wb"):0;if(o){fwrite(M+R[0],1,R[1],o);fclose(o);}} break;
     case 0: { u n=R[0]; double k=n; printf("%-8.8s insn86 %u  arm/insn %.1f  cyc %.1f = base %.1f + I %.1f + D %.1f + W %.1f | miss/100: I %.1f D %.1f  writes %.2f\n",getenv("NAME")?getenv("NAME"):"",n,ins/k,cyc/k,(cyc-stall_i-stall_d-stall_w)/k,stall_i/k,stall_d/k,stall_w/k,100*mi/k,100*md/k,nw/k);
       for(i=0;i<65536;i++)if(sh[i])printf("%u %02X %02X\n",sh[i],i&255,i>>8);
       if(tr){FILE*o=fopen(getenv("TR"),"wb");fwrite(&n,4,1,o);fwrite(tr,4,ntr,o);fclose(o);printf("trace %u lines\n",ntr);}
       if(getenv("HIST")){FILE*o=fopen(getenv("HIST"),"w");for(i=0;i<MS>>4;i++)if(hist_i[i]||hist_d[i]||hist_n[i])fprintf(o,"%08x %u %u %u\n",i<<4,hist_i[i],hist_d[i],hist_n[i]);fclose(o);} return 0;}
     default: bad("swi",op);} continue;
  default: bad("op",op);
  }}
}
