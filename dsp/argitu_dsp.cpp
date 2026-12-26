/*
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Enrique Hurtado
 * This program is distributed under the GNU General Public License version 3.
 * See LICENSE for license terms and warranty disclaimer.
 */

#include "argitu_dsp.h"
#include <cmath>
#include <complex>
#include <new>
#define N 2048
#define H (N/4)
#define B (N/2)
#define PI 3.141592653589793
using C = std::complex<float>;
typedef struct {
 int pos;
 float in[2][N],out[2][N],gain[B+1],power[B+1],sum[B+2];
 C x[2][N];
} State;
struct ArgituDSP {
 float rate,w[N],tilt[B+1],bass[B+1],fast,slow;
 C tw[B];
 State s;
};
using EQ = ArgituDSP;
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
    C w=e->tw[j*(B/h)],a=x[i+j],b=x[i+j+h]*(inv?std::conj(w):w);
    x[i+j]=a+b;x[i+j+h]=a-b;
   }
}
ArgituDSP *argitu_create(double rate){
 if (!std::isfinite(rate) || rate <= 0) return nullptr;
 EQ *e=new (std::nothrow) EQ{};if(!e)return nullptr;
 e->rate=rate;
 e->fast=1-exp(-H/(rate*.018));e->slow=1-exp(-H/(rate*.115));
 for(int i=0;i<N;i++) e->w[i]=sin(PI*(i+.5)/N);
 for(int i=0;i<B;i++) e->tw[i]=std::polar(1.0,-2*PI*i/N);
 for(int k=0;k<=B;k++){
  double hz=k*rate/N;
  e->tilt[k]=tanh(log((hz+1)/1200)*.62);
  e->bass[k]=.22/(1+hz*hz/48400)-.055/(1+hz*hz/16000000);
 }
 return e;
}
void argitu_destroy(ArgituDSP *e){delete e;}
void argitu_reset(ArgituDSP *e){if(e)e->s=State{};}
uint32_t argitu_frames_until_update(const ArgituDSP *e){return H-(e->s.pos%H);}
static float mean(State*s,int k,int r){
 int l=k-r<1?1:k-r,h=k+r>B?B:k+r;
 return (s->sum[h+1]-s->sum[l])/(h-l+1);
}
static void frame(EQ*e,const float *p){
 State*s=&e->s;
 float lift=p[0]*.01f,dampen=p[1]*.01f,balance=p[2]*.06f,spectral_tilt=p[3]*.05f;
 float bass_contour=p[4],lo=p[5],hi=p[6],mix=p[7]*.01f;
 float trim=expf(.11512925f * p[8]);int delta=p[9]>.5f;
 for(int c=0;c<2;c++){
  for(int i=0;i<N;i++)s->x[c][i]=s->in[c][(s->pos+i)%N]*e->w[i];
  fft(e,s->x[c],0);
 }
 // Linked energy. Compress before averaging to reduce sensitivity to isolated peaks.
 float peak=1e-18f;
 for(int k=1;k<=B;k++){
  float a=0;
  for(int c=0;c<2;c++){C z=s->x[c][k];a+=(z*std::conj(z)).real();}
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
   if(k&&k<B)s->x[c][N-k]=std::conj(s->x[c][k]);
  }
 }
 for(int c=0;c<2;c++){
  fft(e,s->x[c],1);
  // Four overlapping squared sine windows sum to two.
  for(int i=0;i<N;i++)s->out[c][(s->pos+i)%N]+=s->x[c][i].real()*e->w[i]/(2*N);
 }
}
void argitu_process(ArgituDSP *e, uint32_t n, const float *left, const float *right, float *out_left, float *out_right, const float *params){
 State*s=&e->s;
 const float *input[2]={left,right}; float *output[2]={out_left,out_right};
 for(uint32_t i=0;i<n;i++){
  int j=s->pos;
  for(int c=0;c<2;c++)s->in[c][j]=input[c]?input[c][i]:0.f;
  for(int c=0;c<2;c++){if(output[c])output[c][i]=s->out[c][j];s->out[c][j]=0;}
  s->pos=(j+1)%N;
  if(!(s->pos%H))frame(e,params);
 }
}
