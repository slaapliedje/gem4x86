/* OBJS.PRG: every kind of object with every 3D flag, thickness and state, a page per key; the background is light green */
#include <gem.h>
#include <osbind.h>
#include <string.h>
#include <stdio.h>
#define FL3DIND OF_FL3DIND
#define FL3DBAK OF_FL3DBAK
#define FL3DACT OF_FL3DACT
#define SELECTABLE OF_SELECTABLE
#define EXIT OF_EXIT
#define DEFAULT OF_DEFAULT
#define RBUTTON OF_RBUTTON
#define LASTOB OF_LASTOB
static OBJECT t[80]; static TEDINFO ted[80]; static int n;
static char tmpl[]="N: ____", val[]="", txt[80][12];
static int add(int type,int fl,int st,long spec,int x,int y,int w,int h){ int i=n++; t[i].ob_next=i+1; t[i].ob_head=t[i].ob_tail=-1; t[i].ob_type=type; t[i].ob_flags=fl; t[i].ob_state=st; t[i].ob_spec.index=spec; t[i].ob_x=x; t[i].ob_y=y; t[i].ob_width=w; t[i].ob_height=h; return i; }
static long tx(int thick,int col,const char*s,int f){ TEDINFO*e=&ted[n]; strcpy(txt[n],s); e->te_ptext=txt[n]; e->te_ptmplt=f?tmpl:txt[n]; e->te_pvalid="XXXX"; e->te_font=3; e->te_just=f?0:2; e->te_color=col; e->te_thickness=thick; e->te_txtlen=5; e->te_tmplen=8; return (long)e; }
static const int F[4]={0,FL3DIND,FL3DBAK,FL3DACT};
int main(void){ short in[11]={1,1,1,1,1,1,1,1,1,1,2},out[57],h,d,page; short px[4]; int i,j; FILE*o; short a,b,c,e;
 appl_init(); h=graf_handle(&d,&d,&d,&d); v_opnvwk(in,&h,out); wind_update(BEG_MCTRL); graf_mouse(M_OFF,0);
 o=fopen("SYSVAR.TXT","w"); for(i=1;i<=6;i++){ a=b=c=e=-9; a=objc_sysvar(0,i,0,0,&b,&c); fprintf(o,"%d: %d %d %d\n",i,a,b,c);} fclose(o);
 for(page=0;page<6;page++){
  memset(t,0,sizeof t); n=0; add(G_BOX, page==4?0:FL3DBAK, OS_OUTLINED, page==5?0x00FE1100L:0x00021100L, 20,40,600,420);
  if(page==0||page==1||page==4) for(j=0;j<4;j++){ int st=page==1?OS_SELECTED:0, f=F[j], y=14+j*100;
    add(G_BUTTON,f|SELECTABLE,st,(long)"Plain",14,y,72,22); add(G_BUTTON,f|SELECTABLE|EXIT,st,(long)"Exit",104,y,72,22); add(G_BUTTON,f|SELECTABLE|EXIT|DEFAULT,st,(long)"Default",194,y,72,22); add(G_BUTTON,f|SELECTABLE|RBUTTON,st,(long)"Radio",284,y,72,22);
    add(G_BOXCHAR,f,st,0x41FF1100L,374,y,30,22); add(G_BOXCHAR,f,st,0x42011100L,424,y,30,22); add(G_BOXCHAR,f,st,0x43FF1172L,474,y,30,22); add(G_STRING,f,st,(long)"String",524,y,64,16);
    y+=44; add(G_BOX,f,st,0x00FF1100L,14,y,30,30); add(G_BOX,f,st,0x00011100L,64,y,30,30); add(G_BOX,f,st,0x00FE1100L,114,y,30,30); add(G_BOX,f,st,0x00001100L,164,y,30,30); add(G_BOX,f,st,0x00FF1143L,214,y,30,30);
    add(G_BOXTEXT,f,st,tx(-1,0x1180,"text",0),264,y,60,22); add(G_BOXTEXT,f,st,tx(1,0x1100,"trans",0),344,y,60,22); add(G_FBOXTEXT,f,st,tx(-1,0x1180,"ab",1),424,y,80,22); add(G_FTEXT,f,st,tx(0,0x1180,"cd",1),524,y,64,16); }
  if(page==2||page==3) for(j=0;j<4;j++){ static const int S[7]={OS_DISABLED,OS_CROSSED,OS_CHECKED,OS_OUTLINED,OS_SHADOWED,OS_OUTLINED|OS_SHADOWED,OS_SELECTED|OS_DISABLED}; int f=F[j],y=14+j*100; for(i=0;i<7;i++){ int st=S[i]; if(page==2){ add(G_BUTTON,f|SELECTABLE|EXIT,st,(long)"Exit",14+i*82,y,64,22); add(G_BOXTEXT,f,st,tx(-1,0x1180,"text",0),14+i*82,y+44,64,22);} else { add(G_BOX,f,st,0x00FF1100L,14+i*82,y,60,22); add(G_STRING,f,st,(long)"String",14+i*82,y+44,64,16);} } }
  if(page==5){ add(G_BOX,FL3DBAK,0,0x00011100L,40,40,200,100); add(G_BOX,0,0,0x00FF1100L,280,40,200,100); add(G_TEXT,FL3DBAK,0,tx(0,0x1180,"boxed",0),40,180,120,16); add(G_FTEXT,0,0,tx(0,0x1180,"ed",1),200,180,120,16); add(G_BUTTON,SELECTABLE,0,(long)"flat",40,220,80,20); }
  t[0].ob_head=1; t[0].ob_tail=n-1; t[0].ob_next=-1; t[n-1].ob_next=0; t[n-1].ob_flags|=LASTOB;
  vsf_color(h,3); vsf_interior(h,1); px[0]=0; px[1]=0; px[2]=639; px[3]=479; vswr_mode(h,1); wind_update(BEG_UPDATE); v_bar(h,px); objc_draw(t,0,8,0,0,640,480); wind_update(END_UPDATE); evnt_keybd();
 }
 wind_update(END_MCTRL); v_clsvwk(h); graf_mouse(M_ON,0); appl_exit(); return 0; }
