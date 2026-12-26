/*
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Enrique Hurtado
 * This program is distributed under the GNU General Public License version 3.
 * See LICENSE for license terms and warranty disclaimer.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <complex.h>
#define N 2048
#define H (N/4)
#define B (N/2)
#define PI 3.141592653589793
typedef float complex C;
typedef struct { const char *URI; void *data; } Feature;
typedef struct Descriptor D;
struct Descriptor {
 const char *uri;
 void *(*instantiate)(const D*,double,const char*,const Feature*const*);
 void (*connect)(void*,uint32_t,void*);
 void (*activate)(void*);
 void (*run)(void*,uint32_t);
 void (*deactivate)(void*);
 void (*cleanup)(void*);
 const void *(*extension)(const char*);
};
typedef struct {
 int pos;
 float in[2][N],out[2][N],gain[B+1],power[B+1],sum[B+2];
 C x[2][N];
} State;
typedef struct {
 float *p[15],rate,w[N],tilt[B+1],bass[B+1],fast,slow;
 C tw[B];
 State s;
} EQ;
static float clip(float x,float a,float b){return x<a?a:x>b?b:x;}
static void fft(EQ *e,C *x,int inv){
 for(int i=1,j=0;i<N;i++){
  int bit=B;
  while(j&bit){j^=bit;bit>>=1;}
  j^=bit;
  if(i<j){C t=x[i];x[i]=x[j];x[j]=t;}
 }
 for(int h=1;h<N;h*=2)
  for(int i=0;i<N;i+=2*h)
   for(int j=0;j<h;j++){
    C w=e->tw[j*(B/h)],a=x[i+j],b=x[i+j+h]*(inv?conjf(w):w);
    x[i+j]=a+b;x[i+j+h]=a-b;
   }
}
static void *create(const D*d,double rate,const char*path,const Feature*const*f){
 EQ *e=calloc(1,sizeof(EQ));if(!e)return NULL;
 e->rate=rate;
 e->fast=1-exp(-H/(rate*.018));e->slow=1-exp(-H/(rate*.115));
 for(int i=0;i<N;i++) e->w[i]=sin(PI*(i+.5)/N);
 for(int i=0;i<B;i++) e->tw[i]=cexp(-2*PI*I*i/N);
 for(int k=0;k<=B;k++){
  double hz=k*rate/N;
  e->tilt[k]=tanh(log((hz+1)/1200)*.62);
  e->bass[k]=.22/(1+hz*hz/48400)-.055/(1+hz*hz/16000000);
 }
 return e;
}
static void connect_port(void*v,uint32_t i,void*p){if(i<15)((EQ*)v)->p[i]=p;}
static void reset(void*v){EQ*e=v;memset(&e->s,0,sizeof(State));}
static float mean(State*s,int k,int r){
 int l=k-r<1?1:k-r,h=k+r>B?B:k+r;
 return (s->sum[h+1]-s->sum[l])/(h-l+1);
}
static void frame(EQ*e){
 State*s=&e->s;float **p=e->p;
 float lift=*p[4]*.01f,dampen=*p[5]*.01f,balance=*p[6]*.06f,spectral_tilt=*p[7]*.05f;
 float bass_contour=*p[8],lo=*p[9],hi=*p[10],mix=*p[11]*.01f;
 float trim=expf(.11512925f * *p[12]);int delta=*p[13]>.5f;
 for(int c=0;c<2;c++){
  for(int i=0;i<N;i++)s->x[c][i]=s->in[c][(s->pos+i)%N]*e->w[i];
  fft(e,s->x[c],0);
 }
 // Linked energy. Compress before averaging to reduce sensitivity to isolated peaks.
 float peak=1e-18f;
 for(int k=1;k<=B;k++){
  float a=0;
  for(int c=0;c<2;c++){C z=s->x[c][k];a+=crealf(z*conjf(z));}
  s->power[k]+=(a>s->power[k]?e->fast:e->slow)*(a-s->power[k]);
  if(s->power[k]<1e-24f)s->power[k]=0;
  peak=fmaxf(peak,s->power[k]);
  s->sum[k+1]=s->sum[k]+sqrtf(sqrtf(s->power[k]));
 }
 for(int k=0;k<=B;k++){
  float hz=k*e->rate/N,target=0;
  if(hz>=lo&&hz<=hi&&k>0){
   float narrow=mean(s,k,1+k/24),wide=mean(s,k,5+k/3);
   float diff=40*log10f((wide+1e-7f)/(narrow+1e-7f))+balance+spectral_tilt*e->tilt[k];
   float gate=clip((10*log10f((s->power[k]+1e-22f)/(peak+1e-9f))+65)/25,0,1);
   float correction=diff>0?lift*gate*fmaxf(0,diff-.7f):-dampen*fmaxf(0,-diff-.7f);
   float edge=clip(fminf((hz-lo)/(.2f*lo),(hi-hz)/(.15f*hi)),0,1);
   target=edge*clip(8*tanhf(correction*.1f)+bass_contour*e->bass[k],-12,12);
  }
  s->gain[k]+=(fabsf(target)>fabsf(s->gain[k])?e->fast:e->slow)*(target-s->gain[k]);
  float change=expm1f(.11512925f*s->gain[k])*mix;
  float g=(delta?change:1+change)*trim;
  for(int c=0;c<2;c++){
   s->x[c][k]*=g;
   if(k&&k<B)s->x[c][N-k]=conjf(s->x[c][k]);
  }
 }
 for(int c=0;c<2;c++){
  fft(e,s->x[c],1);
  // Four overlapping squared sine windows sum to two.
  for(int i=0;i<N;i++)s->out[c][(s->pos+i)%N]+=crealf(s->x[c][i])*e->w[i]/(2*N);
 }
}
static void run(void*v,uint32_t n){
 EQ*e=v;State*s=&e->s;*e->p[14]=N;
 for(uint32_t i=0;i<n;i++){
  int j=s->pos;
  for(int c=0;c<2;c++)s->in[c][j]=e->p[c][i];
  for(int c=0;c<2;c++){e->p[2+c][i]=s->out[c][j];s->out[c][j]=0;}
  s->pos=(j+1)%N;
  if(!(s->pos%H))frame(e);
 }
}
static const D desc={"urn:argitu:spectral-eq:1",create,connect_port,reset,run,NULL,free,NULL};
const D *lv2_descriptor(uint32_t i){return i?NULL:&desc;}
