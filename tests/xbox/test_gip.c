/* Xbox protocol: init packets, every button, the Xbox button, garbage input. */
#include "gippad.h"
#include <string.h>
#include <stdlib.h>
void gip_reset(void); void gip_on_attach(void); void gip_handle_packet(const u8*,u32);
static u8 out[32][32]; static u32 ol[32]; static int no, nu, bad, n; static pad_state L;
void log_printf(const char*f,...){(void)f;} void log_hex(const char*t,const u8*d,u32 l){(void)t;(void)d;(void)l;}
static int busy,fail; s32 usb_out_idle(void){return !busy;}
s32 usb_send(const u8*d,u32 l){if(fail)return -1;memcpy(out[no&31],d,l);ol[no++&31]=l;return 0;} void vpad_update(const pad_state*s){L=*s;nu++;}
#define C(x) do{n++;if(!(x)){bad++;printf("FAIL %d %s\n",__LINE__,#x);}}while(0)
int main(){ static const u32 b0[8]={0,0,PAD_BTN_MENU,PAD_BTN_VIEW,PAD_BTN_A,PAD_BTN_B,PAD_BTN_X,PAD_BTN_Y},b1[8]={PAD_BTN_UP,PAD_BTN_DOWN,PAD_BTN_LEFT,PAD_BTN_RIGHT,PAD_BTN_LB,PAD_BTN_RB,PAD_BTN_LS,PAD_BTN_RS};
 u8 p[64]; gip_reset(); gip_on_attach();
 C(no==3&&!memcmp(out[0],"\x05\x20\x00\x01\x00",5)&&!memcmp(out[1],"\x0a\x20\x01\x03\x00\x01\x14",7)&&!memcmp(out[2],"\x06\x20\x02\x02\x01\x00",6));
 for(int i=0;i<16;i++){memset(p,0,64);p[0]=0x20;p[3]=0x2c;p[4+i/8]=1<<(i%8);gip_handle_packet(p,48);C(L.buttons==(i<8?b0[i]:b1[i-8]));}
 memset(p,0,64);p[0]=0x20;p[6]=0xff;p[7]=3;p[9]=2;p[10]=0xff;p[11]=0x7f;p[13]=0x80;p[14]=0x34;p[15]=0x12;gip_handle_packet(p,48);C(L.lt==1023&&L.rt==512&&L.lx==32767&&L.ly==-32768&&L.rx==0x1234&&L.ry==0);
 u8 g[6]={7,0x30,0x42,2,1,0x5b};no=0;gip_handle_packet(g,6);C(L.buttons&PAD_BTN_GUIDE);C(no==1&&ol[0]==13&&out[0][0]==1&&out[0][2]==0x42);
 p[4]=0x10;gip_handle_packet(p,48);C(L.buttons==(PAD_BTN_GUIDE|PAD_BTN_A));g[4]=0;gip_handle_packet(g,6);C(L.buttons==PAD_BTN_A);
 no=0;u8 a[32]={2,0x20,1,0x1c};gip_handle_packet(a,32);C(no==3);
 for(int i=0;i<200000;i++){u8*q=malloc(65);u32 l=rand()%65;u8*z=malloc(l?l:1);for(u32 k=0;k<l;k++)z[k]=rand();if(l&&i&1)z[0]=(u8[]){0x20,7,2,1}[rand()&3];gip_handle_packet(z,l);free(z);free(q);}
 s32 gip_tick(void); int k; gip_reset(); for(k=0,no=0;k<30;k++)C(gip_tick()==0); gip_on_attach(); no=0; int h=0; for(k=0;k<30;k++)h+=gip_tick()!=0; C(h==1&&no==0);
 gip_reset(); gip_on_attach(); memset(p,0,64);p[0]=0x20;p[3]=0x2c; gip_handle_packet(p,48); C(L.buttons==0); for(h=0,k=0;k<30;k++)h+=gip_tick()!=0; C(h==0);
 p[22]=1; gip_handle_packet(p,48); C(L.buttons==PAD_BTN_VIEW); gip_handle_packet(p,36); C(L.buttons==0); p[22]=0; gip_handle_packet(p,48); C(L.buttons==0);
 /* rumble: xpad.c's packet; not before the pad has spoken, not while busy, no sequence number lost */
 gip_reset(); no=0; C(gip_rumble(50,60)!=0&&no==0); gip_on_attach(); gip_handle_packet(p,48); no=0;
 busy=1;C(gip_rumble(50,60)!=0&&no==0);busy=0;fail=1;C(gip_rumble(50,60)!=0);fail=0;
 C(gip_rumble(50,60)==0&&no==1&&ol[0]==13&&!memcmp(out[0],"\x09\x00\x03\x09\x00\x0f\x00\x00\x32\x3c\xff\x00\x01",13)); C(gip_rumble(0,0)==0&&out[1][2]==4);
 printf("%d checks, %d failed\n",n,bad);return bad!=0;}
