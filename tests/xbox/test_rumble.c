/* A game's rumble values on their way to the controller, with a made-up kernel part. */
#include "gippad.h"
#include <ppu-lv2.h>
#include <sys/file.h>
#include <string.h>
static u64 entry, magic, motor, base = 0x8000000000605800ULL; static int peeks, oob, n, bad, sent, busy, S, W;
u64 k_peek(u64 a){peeks++;if(a==0x8000000000366658ULL)return entry;if(a==base+0x30)return magic;if(a==base+0x40)return motor;oob++;return ~0ULL;}
static u64 bat=7; static int npoke; void k_poke(u64 a,u64 v){if(a==base+0x58){bat=v;npoke++;}else oob++;} s32 k_call(int k,u64 a,u64 b,u64 c,u64 d){(void)k;(void)a;(void)b;(void)c;(void)d;oob++;return 0;}
void log_printf(const char*f,...){(void)f;}
s32 pad_rumble(u8 s,u8 w){if(busy)return -1;sent++;S=s;W=w;return 0;}
#define C(x) do{n++;if(!(x)){bad++;printf("FAIL %d %s\n",__LINE__,#x);}}while(0)
static void run(int ms){for(;ms>0;ms-=4)rumble_poll(4);}
static void mot(int s,int l){motor=(u64)s<<56|(u64)l<<48;}
static const char *file; static int opened;
s32 sysLv2FsOpen(const char*p,s32 fl,s32*fd,u32 m,const void*a,u64 n){(void)fl;(void)m;(void)a;(void)n;opened++;if(strcmp(p,"/dev_hdd0/padharbor/rumble.txt"))oob++;*fd=3;return file?0:-1;}
s32 sysLv2FsRead(s32 fd,void*b,u64 n,u64*d){(void)fd;*d=strlen(file);if(*d>n)*d=n;memcpy(b,file,*d);return 0;} s32 sysLv2FsClose(s32 fd){(void)fd;return 0;}
static void use(const char*f){file=f;rumble_reset();rumble_settings();}
int main(void){
 use("100 60 0 0\n"); C(opened==1); rumble_settings(); C(opened==1);   /* once per controller */
 const u64 M=0x58424F584B303031ULL;
 /* no kernel part: the original entry, then rubbish; one look a second */
 entry=0x8000000000342100ULL; mot(1,255); rumble_reset(); run(5000); C(sent==0&&oob==0&&peeks<=6);
 entry=base+4; run(3000); entry=~0ULL; run(3000); entry=base; magic=M+1; run(3000); C(sent==0&&oob==0);
 /* it appears later */
 magic=M; mot(0,0); run(3000); C(sent==0); mot(0,0x5e); run(16); C(sent==1&&S==43&&W==0);
 mot(0,255); run(16); C(S==100); mot(1,0); run(16); C(S==0&&W==60); mot(0,1); run(16); C(S==10&&W==0);
 /* held: refreshed each second.  off: sent once, then silence */
 sent=0; run(10000); C(sent>=9&&sent<=10); sent=0; mot(0,0); run(10000); C(sent==1&&S==0&&W==0);
 /* changing all the time: limited, and the last value wins */
 sent=0; for(int i=0;i<250;i++){mot(0,i&1?100:200);rumble_poll(4);} C(sent>=70&&sent<=84); mot(0,33); run(16); C(S==21);
 /* busy: a stop is not lost */
 busy=1; mot(0,0); run(500); C(S==21); busy=0; run(8); C(S==0&&W==0);
 /* another controller: motors off, and a running rumble is sent again */
 mot(0,90); run(16); sent=0; rumble_reset(); run(16); C(sent==1&&S==41); C(oob==0);
 /* settings: defaults, limits, rubbish */
 const struct{const char*f;int l,s;}t[]={{0,55,45},{"",55,45},{"20",20,45},{"20,10",20,45},{"  0 0 0",0,0},{"5 0 0 0",5,0},{"40 20 0 100",40,90},{"80 0 9 25",80,22},{"999 4294967299 7",100,100},{"large=30 small=40",30,45},{"abc -",55,45}};
 for(unsigned i=0;i<sizeof t/sizeof*t;i++){mot(0,0);use(t[i].f);run(200);S=W=0;mot(1,255);run(400);C(S==t[i].l&&W==t[i].s);}
 char big[200];memset(big,'7',199);big[199]=0;use(big);mot(0,0);run(200);mot(1,255);run(300);C(S==100&&W==45);
 /* a crash: both motors at full push from rest, then the level; not again while turning */
 use(0); mot(0,0); run(300); mot(0,255); rumble_poll(4); C(S==100&&W==60); run(32); C(S==100); run(16); C(S==55&&W==45);
 mot(0,128); run(16); C(S==32&&W==45); mot(0,0); run(16); C(S==0&&W==0); mot(0,200); run(16); C(S==45&&W==45);
 /* a dirt road: mainly the light motor, no hard push */
 mot(0,0); run(200); mot(0,94); rumble_poll(4); C(S==19&&W==60); run(60); C(S==19&&W==38); mot(0,40); run(60); C(S==5&&W==27);
 /* rises without a step at the border */
 int ps=0,pw=0; for(int v=1;v<256;v++){mot(0,v);run(16);C(S>=ps&&S-ps<=3&&W>=pw&&(v<2||W-pw<=2));ps=S;pw=W;}
 /* a stop during the push counts at once; after a rest there is a new push */
 mot(0,0); run(200); mot(0,200); rumble_poll(4); C(S==100); mot(0,0); run(16); C(S==0&&W==0); run(200); mot(0,200); rumble_poll(4); C(S==100); run(60); C(S==45);
 mot(1,0); run(200); C(S==0&&W==35); mot(1,255); run(60); C(S==55&&W==45);
 /* numbers for the log */
 u32 a,b,c; rumble_stats(&a,&b,&c); mot(0,0); run(20); mot(1,77); run(20); mot(1,99); run(20); mot(0,0); run(20); mot(1,5); run(20); rumble_stats(&a,&b,&c); C(a==5&&b==2&&c==99); rumble_stats(&a,&b,&c); C(!a&&!b&&!c); /* battery: nothing known, then a level, written once each; forgotten with a new controller */
 rumble_reset(); run(1100); C(bat==0); npoke=0; run(500); C(npoke==0); const struct{int p,l;}bt[]={{0,1},{9,1},{10,2},{29,2},{30,3},{49,3},{50,4},{79,4},{80,5},{100,5}};
 for(unsigned i=0;i<10;i++){rumble_battery(bt[i].p);run(16);C(bat==(1ULL<<56|(u64)bt[i].l<<48));} npoke=0; rumble_battery(100); run(100); C(npoke==0); rumble_battery(255); run(16); C(bat==0); rumble_battery(50); run(16); rumble_reset(); run(1100); C(bat==0);
 C(oob==0);
 printf("%d checks, %d failed\n",n,bad); return bad!=0;}
