/* The virtual pad and its type change, against a made-up kernel memory holding only
   the words padtype.c looks at.  With a file name: against that kernel dump. */
#include "gippad.h"
#include <ppu-lv2.h>
#include <stdlib.h>
#include <string.h>
#define SZ 0x800000
static u8 *K,*O; static int peeks,pokes,oob,bad,n; static u64 lastp; static int ins,reg,H; static char lg[200];
#define A(x) ((x)-0x8000000000000000ULL)
u64 k_peek(u64 a){peeks++; if(A(a)>=SZ-8||a%8){oob++;return ~0ULL;} u64 v=0; for(int i=0;i<8;i++)v=v<<8|K[A(a)+i]; return v;}
static void put(u64 o,u64 v){for(int i=7;i>=0;i--){K[o+i]=v;v>>=8;}}
void k_poke(u64 a,u64 v){pokes++;lastp=A(a); if(A(a)>=SZ-8)oob++; else put(A(a),v);}
#include <stdarg.h>
void log_printf(const char*f,...){va_list v;va_start(v,f);vsnprintf(lg,sizeof lg,f,v);va_end(v);}
s32 k_call(int k,u64 a,u64 b,u64 c,u64 d){(void)a;(void)c;(void)d;if(k==574){reg++;*(s32*)(uintptr_t)b=H;}return 0;}
s32 cellPadLddRegisterController(void){return -1;} static int unreg; static padData lastd; s32 cellPadLddUnregisterController(s32 h){(void)h;unreg++;return 0;}
s32 cellPadLddGetPortNo(s32 h){(void)h;return 0;} s32 cellPadSetPortSetting(u32 a,u32 b){(void)a;(void)b;return 0;}
s32 cellPadLddDataInsert(s32 h,padData*d){(void)h;lastd=*d;ins++;return 0;}
#define C(x) do{n++;if(!(x)){bad++;printf("FAIL %d %s\n",__LINE__,#x);}}while(0)
#define B0 0x8000000000000000ULL
static u64 mgr; static void fresh(void){memcpy(K,O,SZ);mgr=0x4f3200;put(A(k_peek(B0+0x351ea8)),B0+mgr);for(int i=0;i<16;i++)put(mgr+96+8*i,0);peeks=pokes=oob=0;lastp=0;}
static int slept,appear=-1; static void obj(int slot,u64 at,u64 vt,u32 st,int h,u64 info){memset(K+at,0,368);put(at,B0+vt);put(at+8,(u64)st<<32);K[at+32]=h;put(at+104,info);put(mgr+96+8*slot,B0+at);}
void t_usleep(unsigned us){slept+=us;if(appear>=0&&slept>=appear){appear=-1;obj(0,0x60e200,0x3665f0,1,H,5ULL<<24);}}
int main(int c,char**v){K=calloc(SZ,1);O=calloc(SZ,1);
 if(c>1){FILE*f=fopen(v[1],"rb");if(!f||fread(O,1,SZ,f)!=SZ)return 2;}
 else{put(0x291768,0x4BFFFF7C2F840002ULL);put(0x291868,0x3923006889030068ULL);put(0x292168,0x7C0802A6FBA100A8ULL);put(0x351ea8,B0+0x479b38);memcpy(O,K,SZ);} const u64 V=5ULL<<24,D=0x054C026802000000ULL;
 fresh(); C(padtype_apply(0)==0&&!pokes&&!oob);
 fresh(); obj(0,0x5eb800,0x366430,1,0,0x054C026802000000ULL); obj(1,0x60e200,0x3665f0,1,0,V); C(padtype_apply(0)==1&&pokes==1&&lastp==0x60e268&&k_peek(B0+0x60e268)==D); pokes=0; C(padtype_apply(0)==1&&pokes==0);
 fresh(); obj(1,0x60e200,0x3665f0,1,3,V); C(padtype_apply(0)==0&&!pokes); C(padtype_apply(3)==1&&pokes==1);
 fresh(); obj(0,0x60e200,0x3665f0,0,0,V); C(padtype_apply(0)==0&&!pokes);
 fresh(); obj(0,0x60e200,0x3665f0,1,0,0x1234567805000000ULL); C(padtype_apply(0)==-1&&!pokes);
 fresh(); obj(0,0x60e200,0x366430,1,0,V); C(padtype_apply(0)==0&&!pokes);
 u64 sig[3]={0x291768,0x291868,0x292168}; for(int i=0;i<3;i++){fresh();obj(0,0x60e200,0x3665f0,1,0,V);K[sig[i]+3]^=1;C(padtype_apply(0)==-1&&!pokes&&peeks<=3);}
 fresh(); put(0x351ea8,0); C(padtype_apply(0)==-1&&!pokes&&!oob); fresh(); put(mgr+96,~0ULL); put(mgr+104,B0+0x60e204); C(padtype_apply(0)==0&&!pokes&&!oob); C(padtype_apply(-1)==-1);
 srand(1); int w=0; for(int k=0;k<300;k++){memcpy(K+mgr,O+mgr,0x108); for(int i=0;i<16;i++)put(mgr+96+8*i,((u64)rand()<<33)^((u64)rand()<<8)^rand()); pokes=0; padtype_apply(rand()%6); w+=pokes;} C(w==0);
 /* the whole path: object appears after 100 ms, then again after a reconnect */
 for(int round=0;round<2;round++){fresh();H=round;ins=0;lg[0]=0;vpad_connect();pad_state s;memset(&s,0,sizeof s);vpad_update(&s);for(int i=0;i<25;i++)vpad_repeat(4);C(!pokes);obj(0,0x60e200,0x3665f0,1,round,V);for(int i=0;i<500;i++)vpad_repeat(4);C(pokes==1&&strstr(lg,": yes"));C(ins==1+262);vpad_disconnect();}
 fresh();H=0;lg[0]=0;vpad_connect();for(int i=0;i<1000;i++)vpad_repeat(4);C(!pokes&&strstr(lg,": no,"));int p0=peeks;for(int i=0;i<1000;i++)vpad_repeat(4);C(peeks==p0);
 /* the object appears 3 ms after registering: changed within the next millisecond */
 vpad_disconnect();fresh();H=0;slept=0;appear=3000;reg=0;vpad_connect();C(pokes==1&&slept<=4000&&reg==1);
 /* unplugged with A held: nothing pressed, same registration when plugged in again */
 pad_state p;memset(&p,0,sizeof p);p.buttons=PAD_BTN_A;vpad_update(&p);C(lastd.button[PAD_BUTTON_OFFSET_DIGITAL2]!=0);
 C(vpad_resume()==0);unreg=0;ins=0;vpad_release();C(lastd.button[PAD_BUTTON_OFFSET_DIGITAL2]==0&&lastd.button[PAD_BUTTON_OFFSET_DIGITAL1]==0);
 for(int i=0;i<3000;i++)vpad_hold(4);C(unreg==0&&ins==1+1500);C(vpad_resume()==1);C(vpad_resume()==0);
 for(int i=0;i<10000;i++)vpad_hold(4);C(unreg==0);C(reg==1&&pokes==1);
 /* not plugged in again: gone after 15 s, once, and the next one registers anew */
 vpad_release();for(int i=0;i<3749;i++)vpad_hold(4);C(unreg==0);vpad_hold(4);C(unreg==1);for(int i=0;i<100;i++)vpad_hold(4);C(unreg==1);C(vpad_resume()==0);
 slept=0;appear=0;vpad_connect();C(reg==2);vpad_release();vpad_disconnect();C(unreg==2&&vpad_resume()==0);vpad_release();C(unreg==2);
 /* another kernel: the wait stays 50 ms, nothing written */
 fresh();K[0x291768]^=1;slept=0;appear=0;vpad_connect();C(slept==50000&&!pokes);vpad_disconnect();
 printf("%d checks, %d failed\n",n,bad);return bad!=0;}
