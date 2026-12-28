#include <stdio.h>
#include <osbind.h>
#define F1(name,op) static double name(double x){ double r; __asm__ volatile(op ".x %1,%0":"=f"(r):"f"(x)); return r; }
F1(at,"fatan") F1(as,"fasin") F1(ac,"facos") F1(ath,"fatanh") F1(sn,"fsin") F1(cs,"fcos") F1(tn,"ftan") F1(sh,"fsinh") F1(ch,"fcosh") F1(th,"ftanh")
F1(ex,"fetox") F1(em,"fetoxm1") F1(e2,"ftwotox") F1(e10,"ftentox") F1(ln,"flogn") F1(lp,"flognp1") F1(l10,"flog10") F1(l2,"flog2") F1(gx,"fgetexp") F1(gm,"fgetman")
F1(ri,"fint") F1(rz,"fintrz") F1(sq,"fsqrt") F1(ab,"fabs") F1(ng,"fneg")
#define F2(name,op) static double name(double a,double b){ __asm__ volatile(op ".x %1,%0":"+f"(a):"f"(b)); return a; }
F2(md,"fmod") F2(rm,"frem") F2(sc,"fscale") F2(dv,"fdiv") F2(mu,"fmul")
static struct { const char *n; double (*f)(double); double a[4]; } t[]={
{"atan",at,{.5,-3.75,1e10,0}},{"asin",as,{.5,-.99,1,0}},{"acos",ac,{.5,-.99,1,0}},{"atanh",ath,{.5,-.9,.01,0}},{"sin",sn,{.5,-3.75,100,0}},{"cos",cs,{.5,-3.75,100,0}},{"tan",tn,{.5,-3.75,100,0}},
{"sinh",sh,{.5,-3.75,.001,20}},{"cosh",ch,{.5,-3.75,.001,20}},{"tanh",th,{.5,-3.75,.001,20}},{"etox",ex,{.5,-3.75,.001,20}},{"etoxm1",em,{.5,-3.75,.001,20}},{"2tox",e2,{.5,-3.75,10,100}},{"10tox",e10,{.5,-3.75,10,2}},
{"logn",ln,{.5,3.75,1e10,1}},{"lognp1",lp,{.5,-.75,1e-10,0}},{"log10",l10,{.5,3.75,1e10,1}},{"log2",l2,{.5,3.75,1024,1}},{"getexp",gx,{.5,-3.75,1e10,1}},{"getman",gm,{.5,-3.75,1e10,1}},
{"int",ri,{2.5,-3.75,1e15,3.5}},{"intrz",rz,{2.5,-3.75,1e15,.9}},{"sqrt",sq,{2,3.75,1e10,1}},{"abs",ab,{-2,3.75,0,1}},{"neg",ng,{-2,3.75,1e10,1}}};
static struct { const char *n; double (*f)(double,double); } u[]={{"mod",md},{"rem",rm},{"scale",sc},{"div",dv},{"mul",mu}};
int main(void){ int i,j; static double p[4][2]={{7.5,2},{-7.5,2},{1e6,7},{11,4}};
 for(i=0;i<sizeof t/sizeof*t;i++){ printf("%s",t[i].n); for(j=0;j<4;j++) printf(" %.14g",t[i].f(t[i].a[j])); printf("\r\n"); }
 for(i=0;i<5;i++){ printf("%s",u[i].n); for(j=0;j<4;j++) printf(" %.14g",u[i].f(p[j][0],p[j][1])); printf("\r\n"); } return 0; }
