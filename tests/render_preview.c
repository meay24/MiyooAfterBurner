#include "../src/abrender.h"
int main(int argc,char**argv){
  AbCfg c; AbStats s; static uint8_t buf[AB_MAXW*AB_MAXH*4]; int i,w,h;
  ab_cfg_defaults(&c); memset(&s,0,sizeof s);
  for(i=0;i<60;i++){ s.val[0]=45+(i*7)%20; s.val[1]=30+(i*5)%15; s.val[2]=20+(i*11)%50; s.val[3]=50+i/6; s.val[4]=84; ab_hist_push(&s);}
  for(i=1;i<argc;i++) ab_cfg_parse_line(&c,argv[i]);
  if(!ab_render(&c,&s,buf,4,&w,&h)) return 1;
  printf("P6\n%d %d\n255\n",w,h);
  for(i=0;i<w*h;i++){ uint32_t p=((uint32_t*)buf)[i]; putchar(p>>16&255);putchar(p>>8&255);putchar(p&255);}
}
