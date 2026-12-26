/*
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Enrique Hurtado
 * This program is distributed under the GNU General Public License version 3.
 * See LICENSE for license terms and warranty disclaimer.
 */

#include <stdlib.h>
#include "dsp/argitu_dsp.h"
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
 ArgituDSP *dsp;
 float *p[15];
} EQ;
static void *create(const D*d,double rate,const char*path,const Feature*const*f){
 (void)d; (void)path; (void)f;
 EQ *e=calloc(1,sizeof(EQ));if(!e)return NULL;
 e->dsp=argitu_create(rate);
 if(!e->dsp){free(e);return NULL;}
 return e;
}
static void connect_port(void*v,uint32_t i,void*p){if(i<15)((EQ*)v)->p[i]=p;}
static void reset(void*v){argitu_reset(((EQ*)v)->dsp);}
static void run(void*v,uint32_t n){
 EQ*e=v; float params[ARGITU_PARAM_COUNT];
 for(unsigned i=0;i<ARGITU_PARAM_COUNT;i++)params[i]=*e->p[i+4];
 *e->p[14]=ARGITU_LATENCY;
 argitu_process(e->dsp,n,e->p[0],e->p[1],e->p[2],e->p[3],params);
}
static void destroy(void *v){EQ*e=v;argitu_destroy(e->dsp);free(e);}
static const D desc={"urn:argitu:spectral-eq:1",create,connect_port,reset,run,NULL,destroy,NULL};
const D *lv2_descriptor(uint32_t i){return i?NULL:&desc;}
