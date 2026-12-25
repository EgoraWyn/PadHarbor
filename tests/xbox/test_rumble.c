/* A game's rumble values on their way to the controller, with a made-up kernel part. */
#include "gippad.h"
#include <ppu-lv2.h>
static u64 entry, magic, motor, base = 0x8000000000605800ULL; static int peeks, oob, n, bad, sent, busy, S, W;
u64 k_peek(u64 a){peeks++;if(a==0x8000000000366658ULL)return entry;if(a==base+0x30)return magic;if(a==base+0x40)return motor;oob++;return ~0ULL;}
void k_poke(u64 a,u64 v){(void)a;(void)v;oob++;} s32 k_call(int k,u64 a,u64 b,u64 c,u64 d){(void)k;(void)a;(void)b;(void)c;(void)d;oob++;return 0;}
void log_printf(const char*f,...){(void)f;}
s32 gip_rumble(u8 s,u8 w){if(busy)return -1;sent++;S=s;W=w;return 0;}
#define C(x) do{n++;if(!(x)){bad++;printf("FAIL %d %s\n",__LINE__,#x);}}while(0)
static void run(int ms){for(;ms>0;ms-=4)rumble_poll(4);}
static void mot(int s,int l){motor=(u64)s<<56|(u64)l<<48;}
int main(void){
 const u64 M=0x58424F584B303031ULL;
 /* no kernel part: the original entry, then rubbish; one look a second */
 entry=0x8000000000342100ULL; mot(1,255); rumble_reset(); run(5000); C(sent==0&&oob==0&&peeks<=6);
 entry=base+4; run(3000); entry=~0ULL; run(3000); entry=base; magic=M+1; run(3000); C(sent==0&&oob==0);
 /* it appears later */
 magic=M; mot(0,0); run(3000); C(sent==0); mot(0,0x5e); run(16); C(sent==1&&S==37&&W==0);
 mot(0,255); run(16); C(S==100); mot(1,0); run(16); C(S==0&&W==60); mot(0,1); run(16); C(S==1&&W==0);
 /* held: refreshed each second.  off: sent once, then silence */
 sent=0; run(10000); C(sent>=9&&sent<=10); sent=0; mot(0,0); run(10000); C(sent==1&&S==0&&W==0);
 /* changing all the time: limited, and the last value wins */
 sent=0; for(int i=0;i<250;i++){mot(0,i&1?100:200);rumble_poll(4);} C(sent>=70&&sent<=84); mot(0,33); run(16); C(S==13);
 /* busy: a stop is not lost */
 busy=1; mot(0,0); run(500); C(S==13); busy=0; run(8); C(S==0&&W==0);
 /* another controller: motors off, and a running rumble is sent again */
 mot(0,90); run(16); sent=0; rumble_reset(); run(16); C(sent==1&&S==36); C(oob==0);
 printf("%d checks, %d failed\n",n,bad); return bad!=0;}
