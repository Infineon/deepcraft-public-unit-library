/*
 * Float32 port of pocketfft (C version) for generated code that may not use the heap.
 *
 * Upstream: https://github.com/mreineck/pocketfft (C), the FFT behind numpy.fft.
 * Changes from upstream:
 *   - Transforms run in float32; twiddle factors are computed in double, then rounded.
 *   - Twiddles come from cos/sin per entry instead of the double-precision tables.
 *   - Plans live in a caller-provided persistent buffer, temporaries in a caller-provided
 *     scratch buffer, so nothing is allocated on the heap.
 *   - Bluestein pads to the next power of two >= 2n-1, so callers can size buffers
 *     with a closed-form bound.
 *   - Names are prefixed pfft_ to keep them apart from other generated code.
 *
 * Copyright (C) 2004-2019 Max-Planck-Society
 * Author: Martin Reinecke
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without modification,
 * are permitted provided that the following conditions are met:
 *
 * * Redistributions of source code must retain the above copyright notice, this
 *   list of conditions and the following disclaimer.
 * * Redistributions in binary form must reproduce the above copyright notice, this
 *   list of conditions and the following disclaimer in the documentation and/or
 *   other materials provided with the distribution.
 * * Neither the name of the copyright holder nor the names of its contributors may
 *   be used to endorse or promote products derived from this software without
 *   specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR
 * ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
 * ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#pragma IMAGINET_INCLUDES_BEGIN
#include <math.h>
#include <string.h>
#include <stddef.h>
#include <stdint.h>
#pragma IMAGINET_INCLUDES_END

#pragma IMAGINET_FRAGMENT_BEGIN "pfft_core"
// pocketfft, Copyright (C) 2004-2019 Max-Planck-Society, BSD-3-Clause (https://github.com/mreineck/pocketfft).
// Float32 port for Imagimob DEEPCRAFT Studio; licence text in libfft/pocketfft_LICENSE.md.
typedef float pfft_real;
typedef struct pfft_cmplx { pfft_real r, i; } pfft_cmplx;

typedef struct pfft_arena
  {
  unsigned char *base;
  size_t size, used, peak;
  } pfft_arena;

// Plans are built and run one at a time, so the active arenas can be file-scope.
static pfft_arena *pfft_plan_arena;
static pfft_arena *pfft_scratch_arena;

static void *pfft_arena_alloc(pfft_arena *arena, size_t bytes)
  {
  uintptr_t start = ((uintptr_t)(arena->base + arena->used) + 7u) & ~(uintptr_t)7u;
  size_t offset = (size_t)(start - (uintptr_t)arena->base);
  if (offset + bytes > arena->size) return NULL;
  arena->used = offset + bytes;
  if (arena->used > arena->peak) arena->peak = arena->used;
  return (void *)start;
  }

// pocketfft frees scratch in reverse order of allocation, so a free pops back to ptr.
static void pfft_arena_release(pfft_arena *arena, void *ptr)
  {
  if (ptr != NULL) arena->used = (size_t)((unsigned char *)ptr - arena->base);
  }

#define PFFT_PLAN_ALLOC(type,num) ((type *)pfft_arena_alloc(pfft_plan_arena, (num)*sizeof(type)))
#define PFFT_SCRATCH_ALLOC(type,num) ((type *)pfft_arena_alloc(pfft_scratch_arena, (num)*sizeof(type)))
#define PFFT_SCRATCH_FREE(ptr) pfft_arena_release(pfft_scratch_arena, (ptr))

#define PFFT_SWAP(a,b,type) \
  do { type tmp_=(a); (a)=(b); (b)=tmp_; } while(0)

#ifdef __GNUC__
#define PFFT_NOINLINE __attribute__((noinline))
#define PFFT_WUR __attribute__ ((warn_unused_result))
#else
#define PFFT_NOINLINE
#define PFFT_WUR
#endif

#define PFFT_NFCT 25

// cos and sin of 2*pi*k/n
static void pfft_sincos_2pibyn(size_t k, size_t n, pfft_real *re, pfft_real *im)
  {
  double angle = 6.283185307179586476925286766559 * (double)(k % n) / (double)n;
  *re = (pfft_real)cos(angle);
  *im = (pfft_real)sin(angle);
  }

PFFT_NOINLINE static size_t pfft_largest_prime_factor (size_t n)
  {
  size_t res=1;
  size_t tmp;
  while (((tmp=(n>>1))<<1)==n)
    { res=2; n=tmp; }

  size_t limit=(size_t)sqrt(n+0.01);
  for (size_t x=3; x<=limit; x+=2)
  while (((tmp=(n/x))*x)==n)
    {
    res=x;
    n=tmp;
    limit=(size_t)sqrt(n+0.01);
    }
  if (n>1) res=n;

  return res;
  }

PFFT_NOINLINE static double pfft_cost_guess (size_t n)
  {
  const double lfp=1.1; // penalty for non-hardcoded larger factors
  size_t ni=n;
  double result=0.;
  size_t tmp;
  while (((tmp=(n>>1))<<1)==n)
    { result+=2; n=tmp; }

  size_t limit=(size_t)sqrt(n+0.01);
  for (size_t x=3; x<=limit; x+=2)
  while ((tmp=(n/x))*x==n)
    {
    result+= (x<=5) ? x : lfp*x; // penalize larger prime factors
    n=tmp;
    limit=(size_t)sqrt(n+0.01);
    }
  if (n>1) result+=(n<=5) ? n : lfp*n;

  return result*ni;
  }

// The Bluestein convolution length: the smallest power of two >= 2n-1.
static size_t pfft_bluestein_size(size_t n)
  {
  size_t n2=1;
  while (n2<2*n-1) n2<<=1;
  return n2;
  }
#pragma IMAGINET_FRAGMENT_END

#pragma IMAGINET_FRAGMENT_BEGIN "pfft_cfftp"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "pfft_core"
typedef struct pfft_cfftp_fctdata
  {
  size_t fct;
  pfft_cmplx *tw, *tws;
  } pfft_cfftp_fctdata;

typedef struct pfft_cfftp_plan_i
  {
  size_t length, nfct;
  pfft_cmplx *mem;
  pfft_cfftp_fctdata fct[PFFT_NFCT];
  } pfft_cfftp_plan_i;
typedef struct pfft_cfftp_plan_i * pfft_cfftp_plan;

#define PMC(a,b,c,d) { a.r=c.r+d.r; a.i=c.i+d.i; b.r=c.r-d.r; b.i=c.i-d.i; }
#define ADDC(a,b,c) { a.r=b.r+c.r; a.i=b.i+c.i; }
#define SCALEC(a,b) { a.r*=b; a.i*=b; }
#define ROT90(a) { pfft_real tmp_=a.r; a.r=-a.i; a.i=tmp_; }
#define ROTM90(a) { pfft_real tmp_=-a.r; a.r=a.i; a.i=tmp_; }
#define CH(a,b,c) ch[(a)+ido*((b)+l1*(c))]
#define CC(a,b,c) cc[(a)+ido*((b)+cdim*(c))]
#define WA(x,i) wa[(i)-1+(x)*(ido-1)]
/* a = b*c */
#define A_EQ_B_MUL_C(a,b,c) { a.r=b.r*c.r-b.i*c.i; a.i=b.r*c.i+b.i*c.r; }
/* a = conj(b)*c*/
#define A_EQ_CB_MUL_C(a,b,c) { a.r=b.r*c.r+b.i*c.i; a.i=b.r*c.i-b.i*c.r; }

#define PMSIGNC(a,b,c,d) { a.r=c.r+sign*d.r; a.i=c.i+sign*d.i; b.r=c.r-sign*d.r; b.i=c.i-sign*d.i; }
/* a = b*c */
#define MULPMSIGNC(a,b,c) { a.r=b.r*c.r-sign*b.i*c.i; a.i=b.r*c.i+sign*b.i*c.r; }
/* a *= b */
#define MULPMSIGNCEQ(a,b) { pfft_real xtmp=a.r; a.r=b.r*a.r-sign*b.i*a.i; a.i=b.r*a.i+sign*b.i*xtmp; }

PFFT_NOINLINE static void pfft_pass2b (size_t ido, size_t l1, const pfft_cmplx * restrict cc,
  pfft_cmplx * restrict ch, const pfft_cmplx * restrict wa)
  {
  const size_t cdim=2;

  if (ido==1)
    for (size_t k=0; k<l1; ++k)
      PMC (CH(0,k,0),CH(0,k,1),CC(0,0,k),CC(0,1,k))
  else
    for (size_t k=0; k<l1; ++k)
      {
      PMC (CH(0,k,0),CH(0,k,1),CC(0,0,k),CC(0,1,k))
      for (size_t i=1; i<ido; ++i)
        {
        pfft_cmplx t;
        PMC (CH(i,k,0),t,CC(i,0,k),CC(i,1,k))
        A_EQ_B_MUL_C (CH(i,k,1),WA(0,i),t)
        }
      }
  }

PFFT_NOINLINE static void pfft_pass2f (size_t ido, size_t l1, const pfft_cmplx * restrict cc,
  pfft_cmplx * restrict ch, const pfft_cmplx * restrict wa)
  {
  const size_t cdim=2;

  if (ido==1)
    for (size_t k=0; k<l1; ++k)
      PMC (CH(0,k,0),CH(0,k,1),CC(0,0,k),CC(0,1,k))
  else
    for (size_t k=0; k<l1; ++k)
      {
      PMC (CH(0,k,0),CH(0,k,1),CC(0,0,k),CC(0,1,k))
      for (size_t i=1; i<ido; ++i)
        {
        pfft_cmplx t;
        PMC (CH(i,k,0),t,CC(i,0,k),CC(i,1,k))
        A_EQ_CB_MUL_C (CH(i,k,1),WA(0,i),t)
        }
      }
  }

#define PREP3(idx) \
        pfft_cmplx t0 = CC(idx,0,k), t1, t2; \
        PMC (t1,t2,CC(idx,1,k),CC(idx,2,k)) \
        CH(idx,k,0).r=t0.r+t1.r; \
        CH(idx,k,0).i=t0.i+t1.i;
#define PARTSTEP3a(u1,u2,twr,twi) \
        { \
        pfft_cmplx ca,cb; \
        ca.r=t0.r+twr*t1.r; \
        ca.i=t0.i+twr*t1.i; \
        cb.i=twi*t2.r; \
        cb.r=-(twi*t2.i); \
        PMC(CH(0,k,u1),CH(0,k,u2),ca,cb) \
        }

#define PARTSTEP3b(u1,u2,twr,twi) \
        { \
        pfft_cmplx ca,cb,da,db; \
        ca.r=t0.r+twr*t1.r; \
        ca.i=t0.i+twr*t1.i; \
        cb.i=twi*t2.r; \
        cb.r=-(twi*t2.i); \
        PMC(da,db,ca,cb) \
        A_EQ_B_MUL_C (CH(i,k,u1),WA(u1-1,i),da) \
        A_EQ_B_MUL_C (CH(i,k,u2),WA(u2-1,i),db) \
        }
PFFT_NOINLINE static void pfft_pass3b (size_t ido, size_t l1, const pfft_cmplx * restrict cc,
  pfft_cmplx * restrict ch, const pfft_cmplx * restrict wa)
  {
  const size_t cdim=3;
  const pfft_real tw1r=-0.5, tw1i= 0.86602540378443864676;

  if (ido==1)
    for (size_t k=0; k<l1; ++k)
      {
      PREP3(0)
      PARTSTEP3a(1,2,tw1r,tw1i)
      }
  else
    for (size_t k=0; k<l1; ++k)
      {
      {
      PREP3(0)
      PARTSTEP3a(1,2,tw1r,tw1i)
      }
      for (size_t i=1; i<ido; ++i)
        {
        PREP3(i)
        PARTSTEP3b(1,2,tw1r,tw1i)
        }
      }
  }
#define PARTSTEP3f(u1,u2,twr,twi) \
        { \
        pfft_cmplx ca,cb,da,db; \
        ca.r=t0.r+twr*t1.r; \
        ca.i=t0.i+twr*t1.i; \
        cb.i=twi*t2.r; \
        cb.r=-(twi*t2.i); \
        PMC(da,db,ca,cb) \
        A_EQ_CB_MUL_C (CH(i,k,u1),WA(u1-1,i),da) \
        A_EQ_CB_MUL_C (CH(i,k,u2),WA(u2-1,i),db) \
        }
PFFT_NOINLINE static void pfft_pass3f (size_t ido, size_t l1, const pfft_cmplx * restrict cc,
  pfft_cmplx * restrict ch, const pfft_cmplx * restrict wa)
  {
  const size_t cdim=3;
  const pfft_real tw1r=-0.5, tw1i= -0.86602540378443864676;

  if (ido==1)
    for (size_t k=0; k<l1; ++k)
      {
      PREP3(0)
      PARTSTEP3a(1,2,tw1r,tw1i)
      }
  else
    for (size_t k=0; k<l1; ++k)
      {
      {
      PREP3(0)
      PARTSTEP3a(1,2,tw1r,tw1i)
      }
      for (size_t i=1; i<ido; ++i)
        {
        PREP3(i)
        PARTSTEP3f(1,2,tw1r,tw1i)
        }
      }
  }

PFFT_NOINLINE static void pfft_pass4b (size_t ido, size_t l1, const pfft_cmplx * restrict cc,
  pfft_cmplx * restrict ch, const pfft_cmplx * restrict wa)
  {
  const size_t cdim=4;

  if (ido==1)
    for (size_t k=0; k<l1; ++k)
      {
      pfft_cmplx t1, t2, t3, t4;
      PMC(t2,t1,CC(0,0,k),CC(0,2,k))
      PMC(t3,t4,CC(0,1,k),CC(0,3,k))
      ROT90(t4)
      PMC(CH(0,k,0),CH(0,k,2),t2,t3)
      PMC(CH(0,k,1),CH(0,k,3),t1,t4)
      }
  else
    for (size_t k=0; k<l1; ++k)
      {
      {
      pfft_cmplx t1, t2, t3, t4;
      PMC(t2,t1,CC(0,0,k),CC(0,2,k))
      PMC(t3,t4,CC(0,1,k),CC(0,3,k))
      ROT90(t4)
      PMC(CH(0,k,0),CH(0,k,2),t2,t3)
      PMC(CH(0,k,1),CH(0,k,3),t1,t4)
      }
      for (size_t i=1; i<ido; ++i)
        {
        pfft_cmplx c2, c3, c4, t1, t2, t3, t4;
        pfft_cmplx cc0=CC(i,0,k), cc1=CC(i,1,k),cc2=CC(i,2,k),cc3=CC(i,3,k);
        PMC(t2,t1,cc0,cc2)
        PMC(t3,t4,cc1,cc3)
        ROT90(t4)
        pfft_cmplx wa0=WA(0,i), wa1=WA(1,i),wa2=WA(2,i);
        PMC(CH(i,k,0),c3,t2,t3)
        PMC(c2,c4,t1,t4)
        A_EQ_B_MUL_C (CH(i,k,1),wa0,c2)
        A_EQ_B_MUL_C (CH(i,k,2),wa1,c3)
        A_EQ_B_MUL_C (CH(i,k,3),wa2,c4)
        }
      }
  }
PFFT_NOINLINE static void pfft_pass4f (size_t ido, size_t l1, const pfft_cmplx * restrict cc,
  pfft_cmplx * restrict ch, const pfft_cmplx * restrict wa)
  {
  const size_t cdim=4;

  if (ido==1)
    for (size_t k=0; k<l1; ++k)
      {
      pfft_cmplx t1, t2, t3, t4;
      PMC(t2,t1,CC(0,0,k),CC(0,2,k))
      PMC(t3,t4,CC(0,1,k),CC(0,3,k))
      ROTM90(t4)
      PMC(CH(0,k,0),CH(0,k,2),t2,t3)
      PMC(CH(0,k,1),CH(0,k,3),t1,t4)
      }
  else
    for (size_t k=0; k<l1; ++k)
      {
      {
      pfft_cmplx t1, t2, t3, t4;
      PMC(t2,t1,CC(0,0,k),CC(0,2,k))
      PMC(t3,t4,CC(0,1,k),CC(0,3,k))
      ROTM90(t4)
      PMC(CH(0,k,0),CH(0,k,2),t2,t3)
      PMC (CH(0,k,1),CH(0,k,3),t1,t4)
      }
      for (size_t i=1; i<ido; ++i)
        {
        pfft_cmplx c2, c3, c4, t1, t2, t3, t4;
        pfft_cmplx cc0=CC(i,0,k), cc1=CC(i,1,k),cc2=CC(i,2,k),cc3=CC(i,3,k);
        PMC(t2,t1,cc0,cc2)
        PMC(t3,t4,cc1,cc3)
        ROTM90(t4)
        pfft_cmplx wa0=WA(0,i), wa1=WA(1,i),wa2=WA(2,i);
        PMC(CH(i,k,0),c3,t2,t3)
        PMC(c2,c4,t1,t4)
        A_EQ_CB_MUL_C (CH(i,k,1),wa0,c2)
        A_EQ_CB_MUL_C (CH(i,k,2),wa1,c3)
        A_EQ_CB_MUL_C (CH(i,k,3),wa2,c4)
        }
      }
  }

#define PREP5(idx) \
        pfft_cmplx t0 = CC(idx,0,k), t1, t2, t3, t4; \
        PMC (t1,t4,CC(idx,1,k),CC(idx,4,k)) \
        PMC (t2,t3,CC(idx,2,k),CC(idx,3,k)) \
        CH(idx,k,0).r=t0.r+t1.r+t2.r; \
        CH(idx,k,0).i=t0.i+t1.i+t2.i;

#define PARTSTEP5a(u1,u2,twar,twbr,twai,twbi) \
        { \
        pfft_cmplx ca,cb; \
        ca.r=t0.r+twar*t1.r+twbr*t2.r; \
        ca.i=t0.i+twar*t1.i+twbr*t2.i; \
        cb.i=twai*t4.r twbi*t3.r; \
        cb.r=-(twai*t4.i twbi*t3.i); \
        PMC(CH(0,k,u1),CH(0,k,u2),ca,cb) \
        }

#define PARTSTEP5b(u1,u2,twar,twbr,twai,twbi) \
        { \
        pfft_cmplx ca,cb,da,db; \
        ca.r=t0.r+twar*t1.r+twbr*t2.r; \
        ca.i=t0.i+twar*t1.i+twbr*t2.i; \
        cb.i=twai*t4.r twbi*t3.r; \
        cb.r=-(twai*t4.i twbi*t3.i); \
        PMC(da,db,ca,cb) \
        A_EQ_B_MUL_C (CH(i,k,u1),WA(u1-1,i),da) \
        A_EQ_B_MUL_C (CH(i,k,u2),WA(u2-1,i),db) \
        }
PFFT_NOINLINE static void pfft_pass5b (size_t ido, size_t l1, const pfft_cmplx * restrict cc,
  pfft_cmplx * restrict ch, const pfft_cmplx * restrict wa)
  {
  const size_t cdim=5;
  const pfft_real tw1r= 0.3090169943749474241,
               tw1i= 0.95105651629515357212,
               tw2r= -0.8090169943749474241,
               tw2i= 0.58778525229247312917;

  if (ido==1)
    for (size_t k=0; k<l1; ++k)
      {
      PREP5(0)
      PARTSTEP5a(1,4,tw1r,tw2r,+tw1i,+tw2i)
      PARTSTEP5a(2,3,tw2r,tw1r,+tw2i,-tw1i)
      }
  else
    for (size_t k=0; k<l1; ++k)
      {
      {
      PREP5(0)
      PARTSTEP5a(1,4,tw1r,tw2r,+tw1i,+tw2i)
      PARTSTEP5a(2,3,tw2r,tw1r,+tw2i,-tw1i)
      }
      for (size_t i=1; i<ido; ++i)
        {
        PREP5(i)
        PARTSTEP5b(1,4,tw1r,tw2r,+tw1i,+tw2i)
        PARTSTEP5b(2,3,tw2r,tw1r,+tw2i,-tw1i)
        }
      }
  }
#define PARTSTEP5f(u1,u2,twar,twbr,twai,twbi) \
        { \
        pfft_cmplx ca,cb,da,db; \
        ca.r=t0.r+twar*t1.r+twbr*t2.r; \
        ca.i=t0.i+twar*t1.i+twbr*t2.i; \
        cb.i=twai*t4.r twbi*t3.r; \
        cb.r=-(twai*t4.i twbi*t3.i); \
        PMC(da,db,ca,cb) \
        A_EQ_CB_MUL_C (CH(i,k,u1),WA(u1-1,i),da) \
        A_EQ_CB_MUL_C (CH(i,k,u2),WA(u2-1,i),db) \
        }
PFFT_NOINLINE static void pfft_pass5f (size_t ido, size_t l1, const pfft_cmplx * restrict cc,
  pfft_cmplx * restrict ch, const pfft_cmplx * restrict wa)
  {
  const size_t cdim=5;
  const pfft_real tw1r= 0.3090169943749474241,
               tw1i= -0.95105651629515357212,
               tw2r= -0.8090169943749474241,
               tw2i= -0.58778525229247312917;

  if (ido==1)
    for (size_t k=0; k<l1; ++k)
      {
      PREP5(0)
      PARTSTEP5a(1,4,tw1r,tw2r,+tw1i,+tw2i)
      PARTSTEP5a(2,3,tw2r,tw1r,+tw2i,-tw1i)
      }
  else
    for (size_t k=0; k<l1; ++k)
      {
      {
      PREP5(0)
      PARTSTEP5a(1,4,tw1r,tw2r,+tw1i,+tw2i)
      PARTSTEP5a(2,3,tw2r,tw1r,+tw2i,-tw1i)
      }
      for (size_t i=1; i<ido; ++i)
        {
        PREP5(i)
        PARTSTEP5f(1,4,tw1r,tw2r,+tw1i,+tw2i)
        PARTSTEP5f(2,3,tw2r,tw1r,+tw2i,-tw1i)
        }
      }
  }

#define PREP7(idx) \
        pfft_cmplx t1 = CC(idx,0,k), t2, t3, t4, t5, t6, t7; \
        PMC (t2,t7,CC(idx,1,k),CC(idx,6,k)) \
        PMC (t3,t6,CC(idx,2,k),CC(idx,5,k)) \
        PMC (t4,t5,CC(idx,3,k),CC(idx,4,k)) \
        CH(idx,k,0).r=t1.r+t2.r+t3.r+t4.r; \
        CH(idx,k,0).i=t1.i+t2.i+t3.i+t4.i;

#define PARTSTEP7a0(u1,u2,x1,x2,x3,y1,y2,y3,out1,out2) \
        { \
        pfft_cmplx ca,cb; \
        ca.r=t1.r+x1*t2.r+x2*t3.r+x3*t4.r; \
        ca.i=t1.i+x1*t2.i+x2*t3.i+x3*t4.i; \
        cb.i=y1*t7.r y2*t6.r y3*t5.r; \
        cb.r=-(y1*t7.i y2*t6.i y3*t5.i); \
        PMC(out1,out2,ca,cb) \
        }
#define PARTSTEP7a(u1,u2,x1,x2,x3,y1,y2,y3) \
        PARTSTEP7a0(u1,u2,x1,x2,x3,y1,y2,y3,CH(0,k,u1),CH(0,k,u2))
#define PARTSTEP7(u1,u2,x1,x2,x3,y1,y2,y3) \
        { \
        pfft_cmplx da,db; \
        PARTSTEP7a0(u1,u2,x1,x2,x3,y1,y2,y3,da,db) \
        MULPMSIGNC (CH(i,k,u1),WA(u1-1,i),da) \
        MULPMSIGNC (CH(i,k,u2),WA(u2-1,i),db) \
        }

PFFT_NOINLINE static void pfft_pass7(size_t ido, size_t l1, const pfft_cmplx * restrict cc,
  pfft_cmplx * restrict ch, const pfft_cmplx * restrict wa, const int sign)
  {
  const size_t cdim=7;
  const pfft_real tw1r= 0.623489801858733530525,
               tw1i= sign * 0.7818314824680298087084f,
               tw2r= -0.222520933956314404289,
               tw2i= sign * 0.9749279121818236070181f,
               tw3r= -0.9009688679024191262361,
               tw3i= sign * 0.4338837391175581204758f;

  if (ido==1)
    for (size_t k=0; k<l1; ++k)
      {
      PREP7(0)
      PARTSTEP7a(1,6,tw1r,tw2r,tw3r,+tw1i,+tw2i,+tw3i)
      PARTSTEP7a(2,5,tw2r,tw3r,tw1r,+tw2i,-tw3i,-tw1i)
      PARTSTEP7a(3,4,tw3r,tw1r,tw2r,+tw3i,-tw1i,+tw2i)
      }
  else
    for (size_t k=0; k<l1; ++k)
      {
      {
      PREP7(0)
      PARTSTEP7a(1,6,tw1r,tw2r,tw3r,+tw1i,+tw2i,+tw3i)
      PARTSTEP7a(2,5,tw2r,tw3r,tw1r,+tw2i,-tw3i,-tw1i)
      PARTSTEP7a(3,4,tw3r,tw1r,tw2r,+tw3i,-tw1i,+tw2i)
      }
      for (size_t i=1; i<ido; ++i)
        {
        PREP7(i)
        PARTSTEP7(1,6,tw1r,tw2r,tw3r,+tw1i,+tw2i,+tw3i)
        PARTSTEP7(2,5,tw2r,tw3r,tw1r,+tw2i,-tw3i,-tw1i)
        PARTSTEP7(3,4,tw3r,tw1r,tw2r,+tw3i,-tw1i,+tw2i)
        }
      }
  }

#define PREP11(idx) \
        pfft_cmplx t1 = CC(idx,0,k), t2, t3, t4, t5, t6, t7, t8, t9, t10, t11; \
        PMC (t2,t11,CC(idx,1,k),CC(idx,10,k)) \
        PMC (t3,t10,CC(idx,2,k),CC(idx, 9,k)) \
        PMC (t4,t9 ,CC(idx,3,k),CC(idx, 8,k)) \
        PMC (t5,t8 ,CC(idx,4,k),CC(idx, 7,k)) \
        PMC (t6,t7 ,CC(idx,5,k),CC(idx, 6,k)) \
        CH(idx,k,0).r=t1.r+t2.r+t3.r+t4.r+t5.r+t6.r; \
        CH(idx,k,0).i=t1.i+t2.i+t3.i+t4.i+t5.i+t6.i;

#define PARTSTEP11a0(u1,u2,x1,x2,x3,x4,x5,y1,y2,y3,y4,y5,out1,out2) \
        { \
        pfft_cmplx ca,cb; \
        ca.r=t1.r+x1*t2.r+x2*t3.r+x3*t4.r+x4*t5.r+x5*t6.r; \
        ca.i=t1.i+x1*t2.i+x2*t3.i+x3*t4.i+x4*t5.i+x5*t6.i; \
        cb.i=y1*t11.r y2*t10.r y3*t9.r y4*t8.r y5*t7.r; \
        cb.r=-(y1*t11.i y2*t10.i y3*t9.i y4*t8.i y5*t7.i ); \
        PMC(out1,out2,ca,cb) \
        }
#define PARTSTEP11a(u1,u2,x1,x2,x3,x4,x5,y1,y2,y3,y4,y5) \
        PARTSTEP11a0(u1,u2,x1,x2,x3,x4,x5,y1,y2,y3,y4,y5,CH(0,k,u1),CH(0,k,u2))
#define PARTSTEP11(u1,u2,x1,x2,x3,x4,x5,y1,y2,y3,y4,y5) \
        { \
        pfft_cmplx da,db; \
        PARTSTEP11a0(u1,u2,x1,x2,x3,x4,x5,y1,y2,y3,y4,y5,da,db) \
        MULPMSIGNC (CH(i,k,u1),WA(u1-1,i),da) \
        MULPMSIGNC (CH(i,k,u2),WA(u2-1,i),db) \
        }

PFFT_NOINLINE static void pfft_pass11 (size_t ido, size_t l1, const pfft_cmplx * restrict cc,
  pfft_cmplx * restrict ch, const pfft_cmplx * restrict wa, const int sign)
  {
  const size_t cdim=11;
  const pfft_real tw1r =        0.8412535328311811688618,
               tw1i = sign * 0.5406408174555975821076f,
               tw2r =        0.4154150130018864255293,
               tw2i = sign * 0.9096319953545183714117f,
               tw3r =       -0.1423148382732851404438,
               tw3i = sign * 0.9898214418809327323761f,
               tw4r =       -0.6548607339452850640569,
               tw4i = sign * 0.755749574354258283774f,
               tw5r =       -0.9594929736144973898904,
               tw5i = sign * 0.2817325568414296977114f;

  if (ido==1)
    for (size_t k=0; k<l1; ++k)
      {
      PREP11(0)
      PARTSTEP11a(1,10,tw1r,tw2r,tw3r,tw4r,tw5r,+tw1i,+tw2i,+tw3i,+tw4i,+tw5i)
      PARTSTEP11a(2, 9,tw2r,tw4r,tw5r,tw3r,tw1r,+tw2i,+tw4i,-tw5i,-tw3i,-tw1i)
      PARTSTEP11a(3, 8,tw3r,tw5r,tw2r,tw1r,tw4r,+tw3i,-tw5i,-tw2i,+tw1i,+tw4i)
      PARTSTEP11a(4, 7,tw4r,tw3r,tw1r,tw5r,tw2r,+tw4i,-tw3i,+tw1i,+tw5i,-tw2i)
      PARTSTEP11a(5, 6,tw5r,tw1r,tw4r,tw2r,tw3r,+tw5i,-tw1i,+tw4i,-tw2i,+tw3i)
      }
  else
    for (size_t k=0; k<l1; ++k)
      {
      {
      PREP11(0)
      PARTSTEP11a(1,10,tw1r,tw2r,tw3r,tw4r,tw5r,+tw1i,+tw2i,+tw3i,+tw4i,+tw5i)
      PARTSTEP11a(2, 9,tw2r,tw4r,tw5r,tw3r,tw1r,+tw2i,+tw4i,-tw5i,-tw3i,-tw1i)
      PARTSTEP11a(3, 8,tw3r,tw5r,tw2r,tw1r,tw4r,+tw3i,-tw5i,-tw2i,+tw1i,+tw4i)
      PARTSTEP11a(4, 7,tw4r,tw3r,tw1r,tw5r,tw2r,+tw4i,-tw3i,+tw1i,+tw5i,-tw2i)
      PARTSTEP11a(5, 6,tw5r,tw1r,tw4r,tw2r,tw3r,+tw5i,-tw1i,+tw4i,-tw2i,+tw3i)
      }
      for (size_t i=1; i<ido; ++i)
        {
        PREP11(i)
        PARTSTEP11(1,10,tw1r,tw2r,tw3r,tw4r,tw5r,+tw1i,+tw2i,+tw3i,+tw4i,+tw5i)
        PARTSTEP11(2, 9,tw2r,tw4r,tw5r,tw3r,tw1r,+tw2i,+tw4i,-tw5i,-tw3i,-tw1i)
        PARTSTEP11(3, 8,tw3r,tw5r,tw2r,tw1r,tw4r,+tw3i,-tw5i,-tw2i,+tw1i,+tw4i)
        PARTSTEP11(4, 7,tw4r,tw3r,tw1r,tw5r,tw2r,+tw4i,-tw3i,+tw1i,+tw5i,-tw2i)
        PARTSTEP11(5, 6,tw5r,tw1r,tw4r,tw2r,tw3r,+tw5i,-tw1i,+tw4i,-tw2i,+tw3i)
        }
      }
  }

#define CX(a,b,c) cc[(a)+ido*((b)+l1*(c))]
#define CX2(a,b) cc[(a)+idl1*(b)]
#define CH2(a,b) ch[(a)+idl1*(b)]

PFFT_NOINLINE static int pfft_passg (size_t ido, size_t ip, size_t l1,
  pfft_cmplx * restrict cc, pfft_cmplx * restrict ch, const pfft_cmplx * restrict wa,
  const pfft_cmplx * restrict csarr, const int sign)
  {
  const size_t cdim=ip;
  size_t ipph = (ip+1)/2;
  size_t idl1 = ido*l1;

  pfft_cmplx * restrict wal=PFFT_SCRATCH_ALLOC(pfft_cmplx,ip);
  if (!wal) return -1;
  wal[0]=(pfft_cmplx){1.f,0.f};
  for (size_t i=1; i<ip; ++i)
    wal[i]=(pfft_cmplx){csarr[i].r,sign*csarr[i].i};

  for (size_t k=0; k<l1; ++k)
    for (size_t i=0; i<ido; ++i)
      CH(i,k,0) = CC(i,0,k);
  for (size_t j=1, jc=ip-1; j<ipph; ++j, --jc)
    for (size_t k=0; k<l1; ++k)
      for (size_t i=0; i<ido; ++i)
        PMC(CH(i,k,j),CH(i,k,jc),CC(i,j,k),CC(i,jc,k))
  for (size_t k=0; k<l1; ++k)
    for (size_t i=0; i<ido; ++i)
      {
      pfft_cmplx tmp = CH(i,k,0);
      for (size_t j=1; j<ipph; ++j)
        ADDC(tmp,tmp,CH(i,k,j))
      CX(i,k,0) = tmp;
      }
  for (size_t l=1, lc=ip-1; l<ipph; ++l, --lc)
    {
    // j=0
    for (size_t ik=0; ik<idl1; ++ik)
      {
      CX2(ik,l).r = CH2(ik,0).r+wal[l].r*CH2(ik,1).r+wal[2*l].r*CH2(ik,2).r;
      CX2(ik,l).i = CH2(ik,0).i+wal[l].r*CH2(ik,1).i+wal[2*l].r*CH2(ik,2).i;
      CX2(ik,lc).r=-wal[l].i*CH2(ik,ip-1).i-wal[2*l].i*CH2(ik,ip-2).i;
      CX2(ik,lc).i=wal[l].i*CH2(ik,ip-1).r+wal[2*l].i*CH2(ik,ip-2).r;
      }

    size_t iwal=2*l;
    size_t j=3, jc=ip-3;
    for (; j<ipph-1; j+=2, jc-=2)
      {
      iwal+=l; if (iwal>ip) iwal-=ip;
      pfft_cmplx xwal=wal[iwal];
      iwal+=l; if (iwal>ip) iwal-=ip;
      pfft_cmplx xwal2=wal[iwal];
      for (size_t ik=0; ik<idl1; ++ik)
        {
        CX2(ik,l).r += CH2(ik,j).r*xwal.r+CH2(ik,j+1).r*xwal2.r;
        CX2(ik,l).i += CH2(ik,j).i*xwal.r+CH2(ik,j+1).i*xwal2.r;
        CX2(ik,lc).r -= CH2(ik,jc).i*xwal.i+CH2(ik,jc-1).i*xwal2.i;
        CX2(ik,lc).i += CH2(ik,jc).r*xwal.i+CH2(ik,jc-1).r*xwal2.i;
        }
      }
    for (; j<ipph; ++j, --jc)
      {
      iwal+=l; if (iwal>ip) iwal-=ip;
      pfft_cmplx xwal=wal[iwal];
      for (size_t ik=0; ik<idl1; ++ik)
        {
        CX2(ik,l).r += CH2(ik,j).r*xwal.r;
        CX2(ik,l).i += CH2(ik,j).i*xwal.r;
        CX2(ik,lc).r -= CH2(ik,jc).i*xwal.i;
        CX2(ik,lc).i += CH2(ik,jc).r*xwal.i;
        }
      }
    }
  PFFT_SCRATCH_FREE(wal);

  // shuffling and twiddling
  if (ido==1)
    for (size_t j=1, jc=ip-1; j<ipph; ++j, --jc)
      for (size_t ik=0; ik<idl1; ++ik)
        {
        pfft_cmplx t1=CX2(ik,j), t2=CX2(ik,jc);
        PMC(CX2(ik,j),CX2(ik,jc),t1,t2)
        }
  else
    {
    for (size_t j=1, jc=ip-1; j<ipph; ++j,--jc)
      for (size_t k=0; k<l1; ++k)
        {
        pfft_cmplx t1=CX(0,k,j), t2=CX(0,k,jc);
        PMC(CX(0,k,j),CX(0,k,jc),t1,t2)
        for (size_t i=1; i<ido; ++i)
          {
          pfft_cmplx x1, x2;
          PMC(x1,x2,CX(i,k,j),CX(i,k,jc))
          size_t idij=(j-1)*(ido-1)+i-1;
          MULPMSIGNC (CX(i,k,j),wa[idij],x1)
          idij=(jc-1)*(ido-1)+i-1;
          MULPMSIGNC (CX(i,k,jc),wa[idij],x2)
          }
        }
    }
  return 0;
  }

#undef CH2
#undef CX2
#undef CX

PFFT_NOINLINE PFFT_WUR static int pfft_pass_all(pfft_cfftp_plan plan, pfft_cmplx c[], pfft_real fct,
  const int sign)
  {
  if (plan->length==1) return 0;
  size_t len=plan->length;
  size_t l1=1, nf=plan->nfct;
  pfft_cmplx *ch = PFFT_SCRATCH_ALLOC(pfft_cmplx, len);
  if (!ch) return -1;
  pfft_cmplx *p1=c, *p2=ch;

  for(size_t k1=0; k1<nf; k1++)
    {
    size_t ip=plan->fct[k1].fct;
    size_t l2=ip*l1;
    size_t ido = len/l2;
    if     (ip==4)
      sign>0 ? pfft_pass4b (ido, l1, p1, p2, plan->fct[k1].tw)
             : pfft_pass4f (ido, l1, p1, p2, plan->fct[k1].tw);
    else if(ip==2)
      sign>0 ? pfft_pass2b (ido, l1, p1, p2, plan->fct[k1].tw)
             : pfft_pass2f (ido, l1, p1, p2, plan->fct[k1].tw);
    else if(ip==3)
      sign>0 ? pfft_pass3b (ido, l1, p1, p2, plan->fct[k1].tw)
             : pfft_pass3f (ido, l1, p1, p2, plan->fct[k1].tw);
    else if(ip==5)
      sign>0 ? pfft_pass5b (ido, l1, p1, p2, plan->fct[k1].tw)
             : pfft_pass5f (ido, l1, p1, p2, plan->fct[k1].tw);
    else if(ip==7)  pfft_pass7 (ido, l1, p1, p2, plan->fct[k1].tw, sign);
    else if(ip==11) pfft_pass11(ido, l1, p1, p2, plan->fct[k1].tw, sign);
    else
      {
      if (pfft_passg(ido, ip, l1, p1, p2, plan->fct[k1].tw, plan->fct[k1].tws, sign))
        { PFFT_SCRATCH_FREE(ch); return -1; }
      PFFT_SWAP(p1,p2,pfft_cmplx *);
      }
    PFFT_SWAP(p1,p2,pfft_cmplx *);
    l1=l2;
    }
  if (p1!=c)
    {
    if (fct!=1.f)
      for (size_t i=0; i<len; ++i)
        {
        c[i].r = ch[i].r*fct;
        c[i].i = ch[i].i*fct;
        }
    else
      memcpy (c,p1,len*sizeof(pfft_cmplx));
    }
  else
    if (fct!=1.f)
      for (size_t i=0; i<len; ++i)
        {
        c[i].r *= fct;
        c[i].i *= fct;
        }
  PFFT_SCRATCH_FREE(ch);
  return 0;
  }

#undef PMSIGNC
#undef A_EQ_B_MUL_C
#undef A_EQ_CB_MUL_C
#undef MULPMSIGNC
#undef MULPMSIGNCEQ

#undef WA
#undef CC
#undef CH
#undef ROT90
#undef SCALEC
#undef ADDC
#undef PMC

PFFT_NOINLINE PFFT_WUR
static int pfft_cfftp_forward(pfft_cfftp_plan plan, pfft_real c[], pfft_real fct)
  { return pfft_pass_all(plan,(pfft_cmplx *)c, fct, -1); }

PFFT_NOINLINE PFFT_WUR
static int pfft_cfftp_backward(pfft_cfftp_plan plan, pfft_real c[], pfft_real fct)
  { return pfft_pass_all(plan,(pfft_cmplx *)c, fct, 1); }

PFFT_NOINLINE PFFT_WUR
static int pfft_cfftp_factorize (pfft_cfftp_plan plan)
  {
  size_t length=plan->length;
  size_t nfct=0;
  while ((length%4)==0)
    { if (nfct>=PFFT_NFCT) return -1; plan->fct[nfct++].fct=4; length>>=2; }
  if ((length%2)==0)
    {
    length>>=1;
    // factor 2 should be at the front of the factor list
    if (nfct>=PFFT_NFCT) return -1;
    plan->fct[nfct++].fct=2;
    PFFT_SWAP(plan->fct[0].fct, plan->fct[nfct-1].fct,size_t);
    }
  size_t maxl=(size_t)(sqrt((double)length))+1;
  for (size_t divisor=3; (length>1)&&(divisor<maxl); divisor+=2)
    if ((length%divisor)==0)
      {
      while ((length%divisor)==0)
        {
        if (nfct>=PFFT_NFCT) return -1;
        plan->fct[nfct++].fct=divisor;
        length/=divisor;
        }
      maxl=(size_t)(sqrt((double)length))+1;
      }
  if (length>1) plan->fct[nfct++].fct=length;
  plan->nfct=nfct;
  return 0;
  }

PFFT_NOINLINE static size_t pfft_cfftp_twsize (pfft_cfftp_plan plan)
  {
  size_t twsize=0, l1=1;
  for (size_t k=0; k<plan->nfct; ++k)
    {
    size_t ip=plan->fct[k].fct, ido= plan->length/(l1*ip);
    twsize+=(ip-1)*(ido-1);
    if (ip>11)
      twsize+=ip;
    l1*=ip;
    }
  return twsize;
  }

PFFT_NOINLINE static void pfft_cfftp_comp_twiddle (pfft_cfftp_plan plan)
  {
  size_t length=plan->length;
  size_t l1=1;
  size_t memofs=0;
  for (size_t k=0; k<plan->nfct; ++k)
    {
    size_t ip=plan->fct[k].fct, ido= length/(l1*ip);
    plan->fct[k].tw=plan->mem+memofs;
    memofs+=(ip-1)*(ido-1);
    for (size_t j=1; j<ip; ++j)
      for (size_t i=1; i<ido; ++i)
        {
        pfft_cmplx *tw=&plan->fct[k].tw[(j-1)*(ido-1)+i-1];
        pfft_sincos_2pibyn(j*l1*i, length, &tw->r, &tw->i);
        }
    if (ip>11)
      {
      plan->fct[k].tws=plan->mem+memofs;
      memofs+=ip;
      for (size_t j=0; j<ip; ++j)
        pfft_sincos_2pibyn(j*l1*ido, length, &plan->fct[k].tws[j].r, &plan->fct[k].tws[j].i);
      }
    l1*=ip;
    }
  }

static pfft_cfftp_plan pfft_make_cfftp_plan (size_t length)
  {
  if (length==0) return NULL;
  pfft_cfftp_plan plan = PFFT_PLAN_ALLOC(pfft_cfftp_plan_i,1);
  if (!plan) return NULL;
  plan->length=length;
  plan->nfct=0;
  for (size_t i=0; i<PFFT_NFCT; ++i)
    plan->fct[i]=(pfft_cfftp_fctdata){0,0,0};
  plan->mem=0;
  if (length==1) return plan;
  if (pfft_cfftp_factorize(plan)!=0) return NULL;
  size_t tws=pfft_cfftp_twsize(plan);
  plan->mem=PFFT_PLAN_ALLOC(pfft_cmplx,tws);
  if (!plan->mem) return NULL;
  pfft_cfftp_comp_twiddle(plan);
  return plan;
  }

#undef PMC
#undef ADDC
#undef SCALEC
#undef ROT90
#undef ROTM90
#undef CH
#undef CC
#undef WA
#undef CX
#undef CX2
#undef CH2
#undef C1
#undef C2
#undef A_EQ_B_MUL_C
#undef A_EQ_CB_MUL_C
#undef PMSIGNC
#undef MULPMSIGNC
#undef MULPMSIGNCEQ
#undef PM
#undef MULPM
#undef PREP3
#undef PARTSTEP3a
#undef PARTSTEP3b
#undef PARTSTEP3f
#undef PREP5
#undef PARTSTEP5a
#undef PARTSTEP5b
#undef PARTSTEP5f
#undef PREP7
#undef PARTSTEP7a0
#undef PARTSTEP7a
#undef PARTSTEP7
#undef PREP11
#undef PARTSTEP11a0
#undef PARTSTEP11a
#undef PARTSTEP11
#pragma IMAGINET_FRAGMENT_END

#pragma IMAGINET_FRAGMENT_BEGIN "pfft_rfftp"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "pfft_core"
typedef struct pfft_rfftp_fctdata
  {
  size_t fct;
  pfft_real *tw, *tws;
  } pfft_rfftp_fctdata;

typedef struct pfft_rfftp_plan_i
  {
  size_t length, nfct;
  pfft_real *mem;
  pfft_rfftp_fctdata fct[PFFT_NFCT];
  } pfft_rfftp_plan_i;
typedef struct pfft_rfftp_plan_i * pfft_rfftp_plan;

#define WA(x,i) wa[(i)+(x)*(ido-1)]
#define PM(a,b,c,d) { a=c+d; b=c-d; }
/* (a+ib) = conj(c+id) * (e+if) */
#define MULPM(a,b,c,d,e,f) { a=c*e+d*f; b=c*f-d*e; }

#define CC(a,b,c) cc[(a)+ido*((b)+l1*(c))]
#define CH(a,b,c) ch[(a)+ido*((b)+cdim*(c))]

PFFT_NOINLINE static void pfft_radf2 (size_t ido, size_t l1, const pfft_real * restrict cc,
  pfft_real * restrict ch, const pfft_real * restrict wa)
  {
  const size_t cdim=2;

  for (size_t k=0; k<l1; k++)
    PM (CH(0,0,k),CH(ido-1,1,k),CC(0,k,0),CC(0,k,1))
  if ((ido&1)==0)
    for (size_t k=0; k<l1; k++)
      {
      CH(    0,1,k) = -CC(ido-1,k,1);
      CH(ido-1,0,k) =  CC(ido-1,k,0);
      }
  if (ido<=2) return;
  for (size_t k=0; k<l1; k++)
    for (size_t i=2; i<ido; i+=2)
      {
      size_t ic=ido-i;
      pfft_real tr2, ti2;
      MULPM (tr2,ti2,WA(0,i-2),WA(0,i-1),CC(i-1,k,1),CC(i,k,1))
      PM (CH(i-1,0,k),CH(ic-1,1,k),CC(i-1,k,0),tr2)
      PM (CH(i  ,0,k),CH(ic  ,1,k),ti2,CC(i  ,k,0))
      }
  }

PFFT_NOINLINE static void pfft_radf3(size_t ido, size_t l1, const pfft_real * restrict cc,
  pfft_real * restrict ch, const pfft_real * restrict wa)
  {
  const size_t cdim=3;
  static const pfft_real taur=-0.5, taui=0.86602540378443864676;

  for (size_t k=0; k<l1; k++)
    {
    pfft_real cr2=CC(0,k,1)+CC(0,k,2);
    CH(0,0,k) = CC(0,k,0)+cr2;
    CH(0,2,k) = taui*(CC(0,k,2)-CC(0,k,1));
    CH(ido-1,1,k) = CC(0,k,0)+taur*cr2;
    }
  if (ido==1) return;
  for (size_t k=0; k<l1; k++)
    for (size_t i=2; i<ido; i+=2)
      {
      size_t ic=ido-i;
      pfft_real di2, di3, dr2, dr3;
      MULPM (dr2,di2,WA(0,i-2),WA(0,i-1),CC(i-1,k,1),CC(i,k,1)) // d2=conj(WA0)*CC1
      MULPM (dr3,di3,WA(1,i-2),WA(1,i-1),CC(i-1,k,2),CC(i,k,2)) // d3=conj(WA1)*CC2
      pfft_real cr2=dr2+dr3; // c add
      pfft_real ci2=di2+di3;
      CH(i-1,0,k) = CC(i-1,k,0)+cr2; // c add
      CH(i  ,0,k) = CC(i  ,k,0)+ci2;
      pfft_real tr2 = CC(i-1,k,0)+taur*cr2; // c add
      pfft_real ti2 = CC(i  ,k,0)+taur*ci2;
      pfft_real tr3 = taui*(di2-di3);  // t3 = taui*i*(d3-d2)?
      pfft_real ti3 = taui*(dr3-dr2);
      PM(CH(i-1,2,k),CH(ic-1,1,k),tr2,tr3) // PM(i) = t2+t3
      PM(CH(i  ,2,k),CH(ic  ,1,k),ti3,ti2) // PM(ic) = conj(t2-t3)
      }
  }

PFFT_NOINLINE static void pfft_radf4(size_t ido, size_t l1, const pfft_real * restrict cc,
  pfft_real * restrict ch, const pfft_real * restrict wa)
  {
  const size_t cdim=4;
  static const pfft_real hsqt2=0.70710678118654752440;

  for (size_t k=0; k<l1; k++)
    {
    pfft_real tr1,tr2;
    PM (tr1,CH(0,2,k),CC(0,k,3),CC(0,k,1))
    PM (tr2,CH(ido-1,1,k),CC(0,k,0),CC(0,k,2))
    PM (CH(0,0,k),CH(ido-1,3,k),tr2,tr1)
    }
  if ((ido&1)==0)
    for (size_t k=0; k<l1; k++)
      {
      pfft_real ti1=-hsqt2*(CC(ido-1,k,1)+CC(ido-1,k,3));
      pfft_real tr1= hsqt2*(CC(ido-1,k,1)-CC(ido-1,k,3));
      PM (CH(ido-1,0,k),CH(ido-1,2,k),CC(ido-1,k,0),tr1)
      PM (CH(    0,3,k),CH(    0,1,k),ti1,CC(ido-1,k,2))
      }
  if (ido<=2) return;
  for (size_t k=0; k<l1; k++)
    for (size_t i=2; i<ido; i+=2)
      {
      size_t ic=ido-i;
      pfft_real ci2, ci3, ci4, cr2, cr3, cr4, ti1, ti2, ti3, ti4, tr1, tr2, tr3, tr4;
      MULPM(cr2,ci2,WA(0,i-2),WA(0,i-1),CC(i-1,k,1),CC(i,k,1))
      MULPM(cr3,ci3,WA(1,i-2),WA(1,i-1),CC(i-1,k,2),CC(i,k,2))
      MULPM(cr4,ci4,WA(2,i-2),WA(2,i-1),CC(i-1,k,3),CC(i,k,3))
      PM(tr1,tr4,cr4,cr2)
      PM(ti1,ti4,ci2,ci4)
      PM(tr2,tr3,CC(i-1,k,0),cr3)
      PM(ti2,ti3,CC(i  ,k,0),ci3)
      PM(CH(i-1,0,k),CH(ic-1,3,k),tr2,tr1)
      PM(CH(i  ,0,k),CH(ic  ,3,k),ti1,ti2)
      PM(CH(i-1,2,k),CH(ic-1,1,k),tr3,ti4)
      PM(CH(i  ,2,k),CH(ic  ,1,k),tr4,ti3)
      }
  }

PFFT_NOINLINE static void pfft_radf5(size_t ido, size_t l1, const pfft_real * restrict cc,
  pfft_real * restrict ch, const pfft_real * restrict wa)
  {
  const size_t cdim=5;
  static const pfft_real tr11= 0.3090169943749474241, ti11=0.95105651629515357212,
                      tr12=-0.8090169943749474241, ti12=0.58778525229247312917;

  for (size_t k=0; k<l1; k++)
    {
    pfft_real cr2, cr3, ci4, ci5;
    PM (cr2,ci5,CC(0,k,4),CC(0,k,1))
    PM (cr3,ci4,CC(0,k,3),CC(0,k,2))
    CH(0,0,k)=CC(0,k,0)+cr2+cr3;
    CH(ido-1,1,k)=CC(0,k,0)+tr11*cr2+tr12*cr3;
    CH(0,2,k)=ti11*ci5+ti12*ci4;
    CH(ido-1,3,k)=CC(0,k,0)+tr12*cr2+tr11*cr3;
    CH(0,4,k)=ti12*ci5-ti11*ci4;
    }
  if (ido==1) return;
  for (size_t k=0; k<l1;++k)
    for (size_t i=2; i<ido; i+=2)
      {
      pfft_real ci2, di2, ci4, ci5, di3, di4, di5, ci3, cr2, cr3, dr2, dr3,
         dr4, dr5, cr5, cr4, ti2, ti3, ti5, ti4, tr2, tr3, tr4, tr5;
      size_t ic=ido-i;
      MULPM (dr2,di2,WA(0,i-2),WA(0,i-1),CC(i-1,k,1),CC(i,k,1))
      MULPM (dr3,di3,WA(1,i-2),WA(1,i-1),CC(i-1,k,2),CC(i,k,2))
      MULPM (dr4,di4,WA(2,i-2),WA(2,i-1),CC(i-1,k,3),CC(i,k,3))
      MULPM (dr5,di5,WA(3,i-2),WA(3,i-1),CC(i-1,k,4),CC(i,k,4))
      PM(cr2,ci5,dr5,dr2)
      PM(ci2,cr5,di2,di5)
      PM(cr3,ci4,dr4,dr3)
      PM(ci3,cr4,di3,di4)
      CH(i-1,0,k)=CC(i-1,k,0)+cr2+cr3;
      CH(i  ,0,k)=CC(i  ,k,0)+ci2+ci3;
      tr2=CC(i-1,k,0)+tr11*cr2+tr12*cr3;
      ti2=CC(i  ,k,0)+tr11*ci2+tr12*ci3;
      tr3=CC(i-1,k,0)+tr12*cr2+tr11*cr3;
      ti3=CC(i  ,k,0)+tr12*ci2+tr11*ci3;
      MULPM(tr5,tr4,cr5,cr4,ti11,ti12)
      MULPM(ti5,ti4,ci5,ci4,ti11,ti12)
      PM(CH(i-1,2,k),CH(ic-1,1,k),tr2,tr5)
      PM(CH(i  ,2,k),CH(ic  ,1,k),ti5,ti2)
      PM(CH(i-1,4,k),CH(ic-1,3,k),tr3,tr4)
      PM(CH(i  ,4,k),CH(ic  ,3,k),ti4,ti3)
      }
  }

#undef CC
#undef CH
#define C1(a,b,c) cc[(a)+ido*((b)+l1*(c))]
#define C2(a,b) cc[(a)+idl1*(b)]
#define CH2(a,b) ch[(a)+idl1*(b)]
#define CC(a,b,c) cc[(a)+ido*((b)+cdim*(c))]
#define CH(a,b,c) ch[(a)+ido*((b)+l1*(c))]
PFFT_NOINLINE static void pfft_radfg(size_t ido, size_t ip, size_t l1,
  pfft_real * restrict cc, pfft_real * restrict ch, const pfft_real * restrict wa,
  const pfft_real * restrict csarr)
  {
  const size_t cdim=ip;
  size_t ipph=(ip+1)/2;
  size_t idl1 = ido*l1;

  if (ido>1)
    {
    for (size_t j=1, jc=ip-1; j<ipph; ++j,--jc)              // 114
      {
      size_t is=(j-1)*(ido-1),
             is2=(jc-1)*(ido-1);
      for (size_t k=0; k<l1; ++k)                            // 113
        {
        size_t idij=is;
        size_t idij2=is2;
        for (size_t i=1; i<=ido-2; i+=2)                      // 112
          {
          pfft_real t1=C1(i,k,j ), t2=C1(i+1,k,j ),
                 t3=C1(i,k,jc), t4=C1(i+1,k,jc);
          pfft_real x1=wa[idij]*t1 + wa[idij+1]*t2,
                 x2=wa[idij]*t2 - wa[idij+1]*t1,
                 x3=wa[idij2]*t3 + wa[idij2+1]*t4,
                 x4=wa[idij2]*t4 - wa[idij2+1]*t3;
          C1(i  ,k,j ) = x1+x3;
          C1(i  ,k,jc) = x2-x4;
          C1(i+1,k,j ) = x2+x4;
          C1(i+1,k,jc) = x3-x1;
          idij+=2;
          idij2+=2;
          }
        }
      }
    }

  for (size_t j=1, jc=ip-1; j<ipph; ++j,--jc)                // 123
    for (size_t k=0; k<l1; ++k)                              // 122
      {
      pfft_real t1=C1(0,k,j), t2=C1(0,k,jc);
      C1(0,k,j ) = t1+t2;
      C1(0,k,jc) = t2-t1;
      }

//everything in C
//memset(ch,0,ip*l1*ido*sizeof(pfft_real));

  for (size_t l=1,lc=ip-1; l<ipph; ++l,--lc)                 // 127
    {
    for (size_t ik=0; ik<idl1; ++ik)                         // 124
      {
      CH2(ik,l ) = C2(ik,0)+csarr[2*l]*C2(ik,1)+csarr[4*l]*C2(ik,2);
      CH2(ik,lc) = csarr[2*l+1]*C2(ik,ip-1)+csarr[4*l+1]*C2(ik,ip-2);
      }
    size_t iang = 2*l;
    size_t j=3, jc=ip-3;
    for (; j<ipph-3; j+=4,jc-=4)              // 126
      {
      iang+=l; if (iang>=ip) iang-=ip;
      pfft_real ar1=csarr[2*iang], ai1=csarr[2*iang+1];
      iang+=l; if (iang>=ip) iang-=ip;
      pfft_real ar2=csarr[2*iang], ai2=csarr[2*iang+1];
      iang+=l; if (iang>=ip) iang-=ip;
      pfft_real ar3=csarr[2*iang], ai3=csarr[2*iang+1];
      iang+=l; if (iang>=ip) iang-=ip;
      pfft_real ar4=csarr[2*iang], ai4=csarr[2*iang+1];
      for (size_t ik=0; ik<idl1; ++ik)                       // 125
        {
        CH2(ik,l ) += ar1*C2(ik,j )+ar2*C2(ik,j +1)
                     +ar3*C2(ik,j +2)+ar4*C2(ik,j +3);
        CH2(ik,lc) += ai1*C2(ik,jc)+ai2*C2(ik,jc-1)
                     +ai3*C2(ik,jc-2)+ai4*C2(ik,jc-3);
        }
      }
    for (; j<ipph-1; j+=2,jc-=2)              // 126
      {
      iang+=l; if (iang>=ip) iang-=ip;
      pfft_real ar1=csarr[2*iang], ai1=csarr[2*iang+1];
      iang+=l; if (iang>=ip) iang-=ip;
      pfft_real ar2=csarr[2*iang], ai2=csarr[2*iang+1];
      for (size_t ik=0; ik<idl1; ++ik)                       // 125
        {
        CH2(ik,l ) += ar1*C2(ik,j )+ar2*C2(ik,j +1);
        CH2(ik,lc) += ai1*C2(ik,jc)+ai2*C2(ik,jc-1);
        }
      }
    for (; j<ipph; ++j,--jc)              // 126
      {
      iang+=l; if (iang>=ip) iang-=ip;
      pfft_real ar=csarr[2*iang], ai=csarr[2*iang+1];
      for (size_t ik=0; ik<idl1; ++ik)                       // 125
        {
        CH2(ik,l ) += ar*C2(ik,j );
        CH2(ik,lc) += ai*C2(ik,jc);
        }
      }
    }
  for (size_t ik=0; ik<idl1; ++ik)                         // 101
    CH2(ik,0) = C2(ik,0);
  for (size_t j=1; j<ipph; ++j)                              // 129
    for (size_t ik=0; ik<idl1; ++ik)                         // 128
      CH2(ik,0) += C2(ik,j);

// everything in CH at this point!
//memset(cc,0,ip*l1*ido*sizeof(pfft_real));

  for (size_t k=0; k<l1; ++k)                                // 131
    for (size_t i=0; i<ido; ++i)                             // 130
      CC(i,0,k) = CH(i,k,0);

  for (size_t j=1, jc=ip-1; j<ipph; ++j,--jc)                // 137
    {
    size_t j2=2*j-1;
    for (size_t k=0; k<l1; ++k)                              // 136
      {
      CC(ido-1,j2,k) = CH(0,k,j);
      CC(0,j2+1,k) = CH(0,k,jc);
      }
    }

  if (ido==1) return;

  for (size_t j=1, jc=ip-1; j<ipph; ++j,--jc)                // 140
    {
    size_t j2=2*j-1;
    for(size_t k=0; k<l1; ++k)                               // 139
      for(size_t i=1, ic=ido-i-2; i<=ido-2; i+=2, ic-=2)      // 138
        {
        CC(i   ,j2+1,k) = CH(i  ,k,j )+CH(i  ,k,jc);
        CC(ic  ,j2  ,k) = CH(i  ,k,j )-CH(i  ,k,jc);
        CC(i+1 ,j2+1,k) = CH(i+1,k,j )+CH(i+1,k,jc);
        CC(ic+1,j2  ,k) = CH(i+1,k,jc)-CH(i+1,k,j );
        }
    }
  }
#undef C1
#undef C2
#undef CH2

#undef CH
#undef CC
#define CH(a,b,c) ch[(a)+ido*((b)+l1*(c))]
#define CC(a,b,c) cc[(a)+ido*((b)+cdim*(c))]

PFFT_NOINLINE static void pfft_radb2(size_t ido, size_t l1, const pfft_real * restrict cc,
  pfft_real * restrict ch, const pfft_real * restrict wa)
  {
  const size_t cdim=2;

  for (size_t k=0; k<l1; k++)
    PM (CH(0,k,0),CH(0,k,1),CC(0,0,k),CC(ido-1,1,k))
  if ((ido&1)==0)
    for (size_t k=0; k<l1; k++)
      {
      CH(ido-1,k,0) = 2.f*CC(ido-1,0,k);
      CH(ido-1,k,1) =-2.f*CC(0    ,1,k);
      }
  if (ido<=2) return;
  for (size_t k=0; k<l1;++k)
    for (size_t i=2; i<ido; i+=2)
      {
      size_t ic=ido-i;
      pfft_real ti2, tr2;
      PM (CH(i-1,k,0),tr2,CC(i-1,0,k),CC(ic-1,1,k))
      PM (ti2,CH(i  ,k,0),CC(i  ,0,k),CC(ic  ,1,k))
      MULPM (CH(i,k,1),CH(i-1,k,1),WA(0,i-2),WA(0,i-1),ti2,tr2)
      }
  }

PFFT_NOINLINE static void pfft_radb3(size_t ido, size_t l1, const pfft_real * restrict cc,
  pfft_real * restrict ch, const pfft_real * restrict wa)
  {
  const size_t cdim=3;
  static const pfft_real taur=-0.5, taui=0.86602540378443864676;

  for (size_t k=0; k<l1; k++)
    {
    pfft_real tr2=2.f*CC(ido-1,1,k);
    pfft_real cr2=CC(0,0,k)+taur*tr2;
    CH(0,k,0)=CC(0,0,k)+tr2;
    pfft_real ci3=2.f*taui*CC(0,2,k);
    PM (CH(0,k,2),CH(0,k,1),cr2,ci3);
    }
  if (ido==1) return;
  for (size_t k=0; k<l1; k++)
    for (size_t i=2; i<ido; i+=2)
      {
      size_t ic=ido-i;
      pfft_real tr2=CC(i-1,2,k)+CC(ic-1,1,k); // t2=CC(I) + conj(CC(ic))
      pfft_real ti2=CC(i  ,2,k)-CC(ic  ,1,k);
      pfft_real cr2=CC(i-1,0,k)+taur*tr2;     // c2=CC +taur*t2
      pfft_real ci2=CC(i  ,0,k)+taur*ti2;
      CH(i-1,k,0)=CC(i-1,0,k)+tr2;         // CH=CC+t2
      CH(i  ,k,0)=CC(i  ,0,k)+ti2;
      pfft_real cr3=taui*(CC(i-1,2,k)-CC(ic-1,1,k));// c3=taui*(CC(i)-conj(CC(ic)))
      pfft_real ci3=taui*(CC(i  ,2,k)+CC(ic  ,1,k));
      pfft_real di2, di3, dr2, dr3;
      PM(dr3,dr2,cr2,ci3) // d2= (cr2-ci3, ci2+cr3) = c2+i*c3
      PM(di2,di3,ci2,cr3) // d3= (cr2+ci3, ci2-cr3) = c2-i*c3
      MULPM(CH(i,k,1),CH(i-1,k,1),WA(0,i-2),WA(0,i-1),di2,dr2) // ch = WA*d2
      MULPM(CH(i,k,2),CH(i-1,k,2),WA(1,i-2),WA(1,i-1),di3,dr3)
      }
  }

PFFT_NOINLINE static void pfft_radb4(size_t ido, size_t l1, const pfft_real * restrict cc,
  pfft_real * restrict ch, const pfft_real * restrict wa)
  {
  const size_t cdim=4;
  static const pfft_real sqrt2=1.41421356237309504880;

  for (size_t k=0; k<l1; k++)
    {
    pfft_real tr1, tr2;
    PM (tr2,tr1,CC(0,0,k),CC(ido-1,3,k))
    pfft_real tr3=2.f*CC(ido-1,1,k);
    pfft_real tr4=2.f*CC(0,2,k);
    PM (CH(0,k,0),CH(0,k,2),tr2,tr3)
    PM (CH(0,k,3),CH(0,k,1),tr1,tr4)
    }
  if ((ido&1)==0)
    for (size_t k=0; k<l1; k++)
      {
      pfft_real tr1,tr2,ti1,ti2;
      PM (ti1,ti2,CC(0    ,3,k),CC(0    ,1,k))
      PM (tr2,tr1,CC(ido-1,0,k),CC(ido-1,2,k))
      CH(ido-1,k,0)=tr2+tr2;
      CH(ido-1,k,1)=sqrt2*(tr1-ti1);
      CH(ido-1,k,2)=ti2+ti2;
      CH(ido-1,k,3)=-sqrt2*(tr1+ti1);
      }
  if (ido<=2) return;
  for (size_t k=0; k<l1;++k)
    for (size_t i=2; i<ido; i+=2)
      {
      pfft_real ci2, ci3, ci4, cr2, cr3, cr4, ti1, ti2, ti3, ti4, tr1, tr2, tr3, tr4;
      size_t ic=ido-i;
      PM (tr2,tr1,CC(i-1,0,k),CC(ic-1,3,k))
      PM (ti1,ti2,CC(i  ,0,k),CC(ic  ,3,k))
      PM (tr4,ti3,CC(i  ,2,k),CC(ic  ,1,k))
      PM (tr3,ti4,CC(i-1,2,k),CC(ic-1,1,k))
      PM (CH(i-1,k,0),cr3,tr2,tr3)
      PM (CH(i  ,k,0),ci3,ti2,ti3)
      PM (cr4,cr2,tr1,tr4)
      PM (ci2,ci4,ti1,ti4)
      MULPM (CH(i,k,1),CH(i-1,k,1),WA(0,i-2),WA(0,i-1),ci2,cr2)
      MULPM (CH(i,k,2),CH(i-1,k,2),WA(1,i-2),WA(1,i-1),ci3,cr3)
      MULPM (CH(i,k,3),CH(i-1,k,3),WA(2,i-2),WA(2,i-1),ci4,cr4)
      }
  }

PFFT_NOINLINE static void pfft_radb5(size_t ido, size_t l1, const pfft_real * restrict cc,
  pfft_real * restrict ch, const pfft_real * restrict wa)
  {
  const size_t cdim=5;
  static const pfft_real tr11= 0.3090169943749474241, ti11=0.95105651629515357212,
                      tr12=-0.8090169943749474241, ti12=0.58778525229247312917;

  for (size_t k=0; k<l1; k++)
    {
    pfft_real ti5=CC(0,2,k)+CC(0,2,k);
    pfft_real ti4=CC(0,4,k)+CC(0,4,k);
    pfft_real tr2=CC(ido-1,1,k)+CC(ido-1,1,k);
    pfft_real tr3=CC(ido-1,3,k)+CC(ido-1,3,k);
    CH(0,k,0)=CC(0,0,k)+tr2+tr3;
    pfft_real cr2=CC(0,0,k)+tr11*tr2+tr12*tr3;
    pfft_real cr3=CC(0,0,k)+tr12*tr2+tr11*tr3;
    pfft_real ci4, ci5;
    MULPM(ci5,ci4,ti5,ti4,ti11,ti12)
    PM(CH(0,k,4),CH(0,k,1),cr2,ci5)
    PM(CH(0,k,3),CH(0,k,2),cr3,ci4)
    }
  if (ido==1) return;
  for (size_t k=0; k<l1;++k)
    for (size_t i=2; i<ido; i+=2)
      {
      size_t ic=ido-i;
      pfft_real tr2, tr3, tr4, tr5, ti2, ti3, ti4, ti5;
      PM(tr2,tr5,CC(i-1,2,k),CC(ic-1,1,k))
      PM(ti5,ti2,CC(i  ,2,k),CC(ic  ,1,k))
      PM(tr3,tr4,CC(i-1,4,k),CC(ic-1,3,k))
      PM(ti4,ti3,CC(i  ,4,k),CC(ic  ,3,k))
      CH(i-1,k,0)=CC(i-1,0,k)+tr2+tr3;
      CH(i  ,k,0)=CC(i  ,0,k)+ti2+ti3;
      pfft_real cr2=CC(i-1,0,k)+tr11*tr2+tr12*tr3;
      pfft_real ci2=CC(i  ,0,k)+tr11*ti2+tr12*ti3;
      pfft_real cr3=CC(i-1,0,k)+tr12*tr2+tr11*tr3;
      pfft_real ci3=CC(i  ,0,k)+tr12*ti2+tr11*ti3;
      pfft_real ci4, ci5, cr5, cr4;
      MULPM(cr5,cr4,tr5,tr4,ti11,ti12)
      MULPM(ci5,ci4,ti5,ti4,ti11,ti12)
      pfft_real dr2, dr3, dr4, dr5, di2, di3, di4, di5;
      PM(dr4,dr3,cr3,ci4)
      PM(di3,di4,ci3,cr4)
      PM(dr5,dr2,cr2,ci5)
      PM(di2,di5,ci2,cr5)
      MULPM(CH(i,k,1),CH(i-1,k,1),WA(0,i-2),WA(0,i-1),di2,dr2)
      MULPM(CH(i,k,2),CH(i-1,k,2),WA(1,i-2),WA(1,i-1),di3,dr3)
      MULPM(CH(i,k,3),CH(i-1,k,3),WA(2,i-2),WA(2,i-1),di4,dr4)
      MULPM(CH(i,k,4),CH(i-1,k,4),WA(3,i-2),WA(3,i-1),di5,dr5)
      }
  }

#undef CC
#undef CH
#define CC(a,b,c) cc[(a)+ido*((b)+cdim*(c))]
#define CH(a,b,c) ch[(a)+ido*((b)+l1*(c))]
#define C1(a,b,c) cc[(a)+ido*((b)+l1*(c))]
#define C2(a,b) cc[(a)+idl1*(b)]
#define CH2(a,b) ch[(a)+idl1*(b)]

PFFT_NOINLINE static void pfft_radbg(size_t ido, size_t ip, size_t l1,
  pfft_real * restrict cc, pfft_real * restrict ch, const pfft_real * restrict wa,
  const pfft_real * restrict csarr)
  {
  const size_t cdim=ip;
  size_t ipph=(ip+1)/ 2;
  size_t idl1 = ido*l1;

  for (size_t k=0; k<l1; ++k)        // 102
    for (size_t i=0; i<ido; ++i)     // 101
      CH(i,k,0) = CC(i,0,k);
  for (size_t j=1, jc=ip-1; j<ipph; ++j, --jc)   // 108
    {
    size_t j2=2*j-1;
    for (size_t k=0; k<l1; ++k)
      {
      CH(0,k,j ) = 2*CC(ido-1,j2,k);
      CH(0,k,jc) = 2*CC(0,j2+1,k);
      }
    }

  if (ido!=1)
    {
    for (size_t j=1, jc=ip-1; j<ipph; ++j,--jc)   // 111
      {
      size_t j2=2*j-1;
      for (size_t k=0; k<l1; ++k)
        for (size_t i=1, ic=ido-i-2; i<=ido-2; i+=2, ic-=2)      // 109
          {
          CH(i  ,k,j ) = CC(i  ,j2+1,k)+CC(ic  ,j2,k);
          CH(i  ,k,jc) = CC(i  ,j2+1,k)-CC(ic  ,j2,k);
          CH(i+1,k,j ) = CC(i+1,j2+1,k)-CC(ic+1,j2,k);
          CH(i+1,k,jc) = CC(i+1,j2+1,k)+CC(ic+1,j2,k);
          }
      }
    }
  for (size_t l=1,lc=ip-1; l<ipph; ++l,--lc)
    {
    for (size_t ik=0; ik<idl1; ++ik)
      {
      C2(ik,l ) = CH2(ik,0)+csarr[2*l]*CH2(ik,1)+csarr[4*l]*CH2(ik,2);
      C2(ik,lc) = csarr[2*l+1]*CH2(ik,ip-1)+csarr[4*l+1]*CH2(ik,ip-2);
      }
    size_t iang=2*l;
    size_t j=3,jc=ip-3;
    for(; j<ipph-3; j+=4,jc-=4)
      {
      iang+=l; if(iang>ip) iang-=ip;
      pfft_real ar1=csarr[2*iang], ai1=csarr[2*iang+1];
      iang+=l; if(iang>ip) iang-=ip;
      pfft_real ar2=csarr[2*iang], ai2=csarr[2*iang+1];
      iang+=l; if(iang>ip) iang-=ip;
      pfft_real ar3=csarr[2*iang], ai3=csarr[2*iang+1];
      iang+=l; if(iang>ip) iang-=ip;
      pfft_real ar4=csarr[2*iang], ai4=csarr[2*iang+1];
      for (size_t ik=0; ik<idl1; ++ik)
        {
        C2(ik,l ) += ar1*CH2(ik,j )+ar2*CH2(ik,j +1)
                    +ar3*CH2(ik,j +2)+ar4*CH2(ik,j +3);
        C2(ik,lc) += ai1*CH2(ik,jc)+ai2*CH2(ik,jc-1)
                    +ai3*CH2(ik,jc-2)+ai4*CH2(ik,jc-3);
        }
      }
    for(; j<ipph-1; j+=2,jc-=2)
      {
      iang+=l; if(iang>ip) iang-=ip;
      pfft_real ar1=csarr[2*iang], ai1=csarr[2*iang+1];
      iang+=l; if(iang>ip) iang-=ip;
      pfft_real ar2=csarr[2*iang], ai2=csarr[2*iang+1];
      for (size_t ik=0; ik<idl1; ++ik)
        {
        C2(ik,l ) += ar1*CH2(ik,j )+ar2*CH2(ik,j +1);
        C2(ik,lc) += ai1*CH2(ik,jc)+ai2*CH2(ik,jc-1);
        }
      }
    for(; j<ipph; ++j,--jc)
      {
      iang+=l; if(iang>ip) iang-=ip;
      pfft_real war=csarr[2*iang], wai=csarr[2*iang+1];
      for (size_t ik=0; ik<idl1; ++ik)
        {
        C2(ik,l ) += war*CH2(ik,j );
        C2(ik,lc) += wai*CH2(ik,jc);
        }
      }
    }
  for (size_t j=1; j<ipph; ++j)
    for (size_t ik=0; ik<idl1; ++ik)
      CH2(ik,0) += CH2(ik,j);
  for (size_t j=1, jc=ip-1; j<ipph; ++j,--jc)   // 124
    for (size_t k=0; k<l1; ++k)
      {
      CH(0,k,j ) = C1(0,k,j)-C1(0,k,jc);
      CH(0,k,jc) = C1(0,k,j)+C1(0,k,jc);
      }

  if (ido==1) return;

  for (size_t j=1, jc=ip-1; j<ipph; ++j, --jc)  // 127
    for (size_t k=0; k<l1; ++k)
      for (size_t i=1; i<=ido-2; i+=2)
        {
        CH(i  ,k,j ) = C1(i  ,k,j)-C1(i+1,k,jc);
        CH(i  ,k,jc) = C1(i  ,k,j)+C1(i+1,k,jc);
        CH(i+1,k,j ) = C1(i+1,k,j)+C1(i  ,k,jc);
        CH(i+1,k,jc) = C1(i+1,k,j)-C1(i  ,k,jc);
        }

// All in CH

  for (size_t j=1; j<ip; ++j)
    {
    size_t is = (j-1)*(ido-1);
    for (size_t k=0; k<l1; ++k)
      {
      size_t idij = is;
      for (size_t i=1; i<=ido-2; i+=2)
        {
        pfft_real t1=CH(i,k,j), t2=CH(i+1,k,j);
        CH(i  ,k,j) = wa[idij]*t1-wa[idij+1]*t2;
        CH(i+1,k,j) = wa[idij]*t2+wa[idij+1]*t1;
        idij+=2;
        }
      }
    }
  }
#undef C1
#undef C2
#undef CH2

#undef CC
#undef CH
#undef PM
#undef MULPM
#undef WA

static void pfft_copy_and_norm(pfft_real *c, pfft_real *p1, size_t n, pfft_real fct)
  {
  if (p1!=c)
    {
    if (fct!=1.f)
      for (size_t i=0; i<n; ++i)
        c[i] = fct*p1[i];
    else
      memcpy (c,p1,n*sizeof(pfft_real));
    }
  else
    if (fct!=1.f)
      for (size_t i=0; i<n; ++i)
        c[i] *= fct;
  }

PFFT_WUR
static int pfft_rfftp_forward(pfft_rfftp_plan plan, pfft_real c[], pfft_real fct)
  {
  if (plan->length==1) return 0;
  size_t n=plan->length;
  size_t l1=n, nf=plan->nfct;
  pfft_real *ch = PFFT_SCRATCH_ALLOC(pfft_real, n);
  if (!ch) return -1;
  pfft_real *p1=c, *p2=ch;

  for(size_t k1=0; k1<nf;++k1)
    {
    size_t k=nf-k1-1;
    size_t ip=plan->fct[k].fct;
    size_t ido=n / l1;
    l1 /= ip;
    if(ip==4)
      pfft_radf4(ido, l1, p1, p2, plan->fct[k].tw);
    else if(ip==2)
      pfft_radf2(ido, l1, p1, p2, plan->fct[k].tw);
    else if(ip==3)
      pfft_radf3(ido, l1, p1, p2, plan->fct[k].tw);
    else if(ip==5)
      pfft_radf5(ido, l1, p1, p2, plan->fct[k].tw);
    else
      {
      pfft_radfg(ido, ip, l1, p1, p2, plan->fct[k].tw, plan->fct[k].tws);
      PFFT_SWAP (p1,p2,pfft_real *);
      }
    PFFT_SWAP (p1,p2,pfft_real *);
    }
  pfft_copy_and_norm(c,p1,n,fct);
  PFFT_SCRATCH_FREE(ch);
  return 0;
  }

PFFT_WUR
static int pfft_rfftp_backward(pfft_rfftp_plan plan, pfft_real c[], pfft_real fct)
  {
  if (plan->length==1) return 0;
  size_t n=plan->length;
  size_t l1=1, nf=plan->nfct;
  pfft_real *ch = PFFT_SCRATCH_ALLOC(pfft_real, n);
  if (!ch) return -1;
  pfft_real *p1=c, *p2=ch;

  for(size_t k=0; k<nf; k++)
    {
    size_t ip = plan->fct[k].fct,
           ido= n/(ip*l1);
    if(ip==4)
      pfft_radb4(ido, l1, p1, p2, plan->fct[k].tw);
    else if(ip==2)
      pfft_radb2(ido, l1, p1, p2, plan->fct[k].tw);
    else if(ip==3)
      pfft_radb3(ido, l1, p1, p2, plan->fct[k].tw);
    else if(ip==5)
      pfft_radb5(ido, l1, p1, p2, plan->fct[k].tw);
    else
      pfft_radbg(ido, ip, l1, p1, p2, plan->fct[k].tw, plan->fct[k].tws);
    PFFT_SWAP (p1,p2,pfft_real *);
    l1*=ip;
    }
  pfft_copy_and_norm(c,p1,n,fct);
  PFFT_SCRATCH_FREE(ch);
  return 0;
  }

PFFT_WUR
static int pfft_rfftp_factorize (pfft_rfftp_plan plan)
  {
  size_t length=plan->length;
  size_t nfct=0;
  while ((length%4)==0)
    { if (nfct>=PFFT_NFCT) return -1; plan->fct[nfct++].fct=4; length>>=2; }
  if ((length%2)==0)
    {
    length>>=1;
    // factor 2 should be at the front of the factor list
    if (nfct>=PFFT_NFCT) return -1;
    plan->fct[nfct++].fct=2;
    PFFT_SWAP(plan->fct[0].fct, plan->fct[nfct-1].fct,size_t);
    }
  size_t maxl=(size_t)(sqrt((double)length))+1;
  for (size_t divisor=3; (length>1)&&(divisor<maxl); divisor+=2)
    if ((length%divisor)==0)
      {
      while ((length%divisor)==0)
        {
        if (nfct>=PFFT_NFCT) return -1;
        plan->fct[nfct++].fct=divisor;
        length/=divisor;
        }
      maxl=(size_t)(sqrt((double)length))+1;
      }
  if (length>1) plan->fct[nfct++].fct=length;
  plan->nfct=nfct;
  return 0;
  }

static size_t pfft_rfftp_twsize(pfft_rfftp_plan plan)
  {
  size_t twsize=0, l1=1;
  for (size_t k=0; k<plan->nfct; ++k)
    {
    size_t ip=plan->fct[k].fct, ido= plan->length/(l1*ip);
    twsize+=(ip-1)*(ido-1);
    if (ip>5) twsize+=2*ip;
    l1*=ip;
    }
  return twsize;
  }

PFFT_NOINLINE static void pfft_rfftp_comp_twiddle (pfft_rfftp_plan plan)
  {
  size_t length=plan->length;
  size_t l1=1;
  pfft_real *ptr=plan->mem;
  for (size_t k=0; k<plan->nfct; ++k)
    {
    size_t ip=plan->fct[k].fct, ido=length/(l1*ip);
    if (k<plan->nfct-1) // last factor doesn't need twiddles
      {
      plan->fct[k].tw=ptr; ptr+=(ip-1)*(ido-1);
      for (size_t j=1; j<ip; ++j)
        for (size_t i=1; i<=(ido-1)/2; ++i)
          pfft_sincos_2pibyn(j*l1*i, length,
            &plan->fct[k].tw[(j-1)*(ido-1)+2*i-2], &plan->fct[k].tw[(j-1)*(ido-1)+2*i-1]);
      }
    if (ip>5) // special factors required by *g functions
      {
      plan->fct[k].tws=ptr; ptr+=2*ip;
      plan->fct[k].tws[0] = 1.f;
      plan->fct[k].tws[1] = 0.f;
      for (size_t i=1; i<=(ip>>1); ++i)
        {
        pfft_real re, im;
        pfft_sincos_2pibyn(i*(length/ip), length, &re, &im);
        plan->fct[k].tws[2*i  ] = re;
        plan->fct[k].tws[2*i+1] = im;
        plan->fct[k].tws[2*(ip-i)  ] = re;
        plan->fct[k].tws[2*(ip-i)+1] = -im;
        }
      }
    l1*=ip;
    }
  }

PFFT_NOINLINE static pfft_rfftp_plan pfft_make_rfftp_plan (size_t length)
  {
  if (length==0) return NULL;
  pfft_rfftp_plan plan = PFFT_PLAN_ALLOC(pfft_rfftp_plan_i,1);
  if (!plan) return NULL;
  plan->length=length;
  plan->nfct=0;
  plan->mem=NULL;
  for (size_t i=0; i<PFFT_NFCT; ++i)
    plan->fct[i]=(pfft_rfftp_fctdata){0,0,0};
  if (length==1) return plan;
  if (pfft_rfftp_factorize(plan)!=0) return NULL;
  size_t tws=pfft_rfftp_twsize(plan);
  plan->mem=PFFT_PLAN_ALLOC(pfft_real,tws);
  if (!plan->mem) return NULL;
  pfft_rfftp_comp_twiddle(plan);
  return plan;
  }

#undef PMC
#undef ADDC
#undef SCALEC
#undef ROT90
#undef ROTM90
#undef CH
#undef CC
#undef WA
#undef CX
#undef CX2
#undef CH2
#undef C1
#undef C2
#undef A_EQ_B_MUL_C
#undef A_EQ_CB_MUL_C
#undef PMSIGNC
#undef MULPMSIGNC
#undef MULPMSIGNCEQ
#undef PM
#undef MULPM
#undef PREP3
#undef PARTSTEP3a
#undef PARTSTEP3b
#undef PARTSTEP3f
#undef PREP5
#undef PARTSTEP5a
#undef PARTSTEP5b
#undef PARTSTEP5f
#undef PREP7
#undef PARTSTEP7a0
#undef PARTSTEP7a
#undef PARTSTEP7
#undef PREP11
#undef PARTSTEP11a0
#undef PARTSTEP11a
#undef PARTSTEP11
#pragma IMAGINET_FRAGMENT_END

#pragma IMAGINET_FRAGMENT_BEGIN "pfft_blue"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "pfft_cfftp"
typedef struct pfft_fftblue_plan_i
  {
  size_t n, n2;
  pfft_cfftp_plan plan;
  pfft_real *mem;
  pfft_real *bk, *bkf;
  } pfft_fftblue_plan_i;
typedef struct pfft_fftblue_plan_i * pfft_fftblue_plan;

PFFT_NOINLINE static pfft_fftblue_plan pfft_make_fftblue_plan (size_t length)
  {
  pfft_fftblue_plan plan = PFFT_PLAN_ALLOC(pfft_fftblue_plan_i,1);
  if (!plan) return NULL;
  plan->n = length;
  plan->n2 = pfft_bluestein_size(plan->n);
  plan->mem = PFFT_PLAN_ALLOC(pfft_real, 2*plan->n+2*plan->n2);
  if (!plan->mem) return NULL;
  plan->bk  = plan->mem;
  plan->bkf = plan->bk+2*plan->n;

/* initialize b_k */
  plan->bk[0] = 1.f;
  plan->bk[1] = 0.f;

  size_t coeff=0;
  for (size_t m=1; m<plan->n; ++m)
    {
    coeff+=2*m-1;
    if (coeff>=2*plan->n) coeff-=2*plan->n;
    pfft_sincos_2pibyn(coeff, 2*plan->n, &plan->bk[2*m], &plan->bk[2*m+1]);
    }

  /* initialize the zero-padded, Fourier transformed b_k. Add normalisation. */
  pfft_real xn2 = (pfft_real)(1./(double)plan->n2);
  plan->bkf[0] = plan->bk[0]*xn2;
  plan->bkf[1] = plan->bk[1]*xn2;
  for (size_t m=2; m<2*plan->n; m+=2)
    {
    plan->bkf[m]   = plan->bkf[2*plan->n2-m]   = plan->bk[m]   *xn2;
    plan->bkf[m+1] = plan->bkf[2*plan->n2-m+1] = plan->bk[m+1] *xn2;
    }
  for (size_t m=2*plan->n;m<=(2*plan->n2-2*plan->n+1);++m)
    plan->bkf[m]=0.f;
  plan->plan=pfft_make_cfftp_plan(plan->n2);
  if (!plan->plan) return NULL;
  if (pfft_cfftp_forward(plan->plan,plan->bkf,1.f)!=0) return NULL;

  return plan;
  }

PFFT_NOINLINE PFFT_WUR
static int pfft_fftblue_fft(pfft_fftblue_plan plan, pfft_real c[], int isign, pfft_real fct)
  {
  size_t n=plan->n;
  size_t n2=plan->n2;
  pfft_real *bk  = plan->bk;
  pfft_real *bkf = plan->bkf;
  pfft_real *akf = PFFT_SCRATCH_ALLOC(pfft_real, 2*n2);
  if (!akf) return -1;

/* initialize a_k and FFT it */
  if (isign>0)
    for (size_t m=0; m<2*n; m+=2)
      {
      akf[m]   = c[m]*bk[m]   - c[m+1]*bk[m+1];
      akf[m+1] = c[m]*bk[m+1] + c[m+1]*bk[m];
      }
  else
    for (size_t m=0; m<2*n; m+=2)
      {
      akf[m]   = c[m]*bk[m]   + c[m+1]*bk[m+1];
      akf[m+1] =-c[m]*bk[m+1] + c[m+1]*bk[m];
      }
  for (size_t m=2*n; m<2*n2; ++m)
    akf[m]=0.f;

  if (pfft_cfftp_forward (plan->plan,akf,fct)!=0)
    { PFFT_SCRATCH_FREE(akf); return -1; }

/* do the convolution */
  if (isign>0)
    for (size_t m=0; m<2*n2; m+=2)
      {
      pfft_real im = -akf[m]*bkf[m+1] + akf[m+1]*bkf[m];
      akf[m  ]  =  akf[m]*bkf[m]   + akf[m+1]*bkf[m+1];
      akf[m+1]  = im;
      }
  else
    for (size_t m=0; m<2*n2; m+=2)
      {
      pfft_real im = akf[m]*bkf[m+1] + akf[m+1]*bkf[m];
      akf[m  ]  = akf[m]*bkf[m]   - akf[m+1]*bkf[m+1];
      akf[m+1]  = im;
      }

/* inverse FFT */
  if (pfft_cfftp_backward (plan->plan,akf,1.f)!=0)
    { PFFT_SCRATCH_FREE(akf); return -1; }

/* multiply by b_k */
  if (isign>0)
    for (size_t m=0; m<2*n; m+=2)
      {
      c[m]   = bk[m]  *akf[m] - bk[m+1]*akf[m+1];
      c[m+1] = bk[m+1]*akf[m] + bk[m]  *akf[m+1];
      }
  else
    for (size_t m=0; m<2*n; m+=2)
      {
      c[m]   = bk[m]  *akf[m] + bk[m+1]*akf[m+1];
      c[m+1] =-bk[m+1]*akf[m] + bk[m]  *akf[m+1];
      }
  PFFT_SCRATCH_FREE(akf);
  return 0;
  }
#pragma IMAGINET_FRAGMENT_END

#pragma IMAGINET_FRAGMENT_BEGIN "pfft_plan_cache"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "pfft_core"
// Sits at the 8-byte aligned start of a caller's plan buffer; the plan is built after it.
// built_at catches a buffer that was copied or moved, since the plan points into it.
typedef struct pfft_plan_header
  {
  uint32_t kind, length;
  void *plan;
  void *built_at;
  } pfft_plan_header;

#define PFFT_KIND_CFFT 0x54464643u
#define PFFT_KIND_RFFT 0x54464652u

static pfft_plan_header *pfft_plan_header_of(void *plan_mem)
  {
  return (pfft_plan_header *)(((uintptr_t)plan_mem + 7u) & ~(uintptr_t)7u);
  }

static pfft_arena pfft_plan_arena_after_header(void *plan_mem, size_t plan_bytes)
  {
  unsigned char *after_header = (unsigned char *)(pfft_plan_header_of(plan_mem) + 1);
  size_t used = (size_t)(after_header - (unsigned char *)plan_mem);
  pfft_arena arena = { (unsigned char *)plan_mem, plan_bytes, used, used };
  return arena;
  }
#pragma IMAGINET_FRAGMENT_END

#pragma IMAGINET_FRAGMENT_BEGIN "pfft_cfft"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "pfft_cfftp"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "pfft_blue"
typedef struct pfft_cfft_plan_i
  {
  pfft_cfftp_plan packplan;
  pfft_fftblue_plan blueplan;
  } pfft_cfft_plan_i;
typedef struct pfft_cfft_plan_i * pfft_cfft_plan;

static pfft_cfft_plan pfft_make_cfft_plan (size_t length)
  {
  if (length==0) return NULL;
  pfft_cfft_plan plan = PFFT_PLAN_ALLOC(pfft_cfft_plan_i,1);
  if (!plan) return NULL;
  plan->blueplan=0;
  plan->packplan=0;
  if ((length<50) || (pfft_largest_prime_factor(length)<=sqrt(length)))
    {
    plan->packplan=pfft_make_cfftp_plan(length);
    if (!plan->packplan) return NULL;
    return plan;
    }
  double comp1 = pfft_cost_guess(length);
  double comp2 = 2*pfft_cost_guess(pfft_bluestein_size(length));
  comp2*=1.5; /* fudge factor that appears to give good overall performance */
  if (comp2<comp1) // use Bluestein
    {
    plan->blueplan=pfft_make_fftblue_plan(length);
    if (!plan->blueplan) return NULL;
    }
  else
    {
    plan->packplan=pfft_make_cfftp_plan(length);
    if (!plan->packplan) return NULL;
    }
  return plan;
  }

PFFT_WUR static int pfft_cfft_backward(pfft_cfft_plan plan, pfft_real c[], pfft_real fct)
  {
  if (plan->packplan)
    return pfft_cfftp_backward(plan->packplan,c,fct);
  return pfft_fftblue_fft(plan->blueplan,c,1,fct);
  }

PFFT_WUR static int pfft_cfft_forward(pfft_cfft_plan plan, pfft_real c[], pfft_real fct)
  {
  if (plan->packplan)
    return pfft_cfftp_forward(plan->packplan,c,fct);
  return pfft_fftblue_fft(plan->blueplan,c,-1,fct);
  }
#pragma IMAGINET_FRAGMENT_END

#pragma IMAGINET_FRAGMENT_BEGIN "pfft_rfft"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "pfft_rfftp"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "pfft_blue"
typedef struct pfft_rfft_plan_i
  {
  pfft_rfftp_plan packplan;
  pfft_fftblue_plan blueplan;
  } pfft_rfft_plan_i;
typedef struct pfft_rfft_plan_i * pfft_rfft_plan;

PFFT_NOINLINE static pfft_rfft_plan pfft_make_rfft_plan (size_t length)
  {
  if (length==0) return NULL;
  pfft_rfft_plan plan = PFFT_PLAN_ALLOC(pfft_rfft_plan_i,1);
  if (!plan) return NULL;
  plan->blueplan=0;
  plan->packplan=0;
  if ((length<50) || (pfft_largest_prime_factor(length)<=sqrt(length)))
    {
    plan->packplan=pfft_make_rfftp_plan(length);
    if (!plan->packplan) return NULL;
    return plan;
    }
  double comp1 = 0.5*pfft_cost_guess(length);
  double comp2 = 2*pfft_cost_guess(pfft_bluestein_size(length));
  comp2*=1.5; /* fudge factor that appears to give good overall performance */
  if (comp2<comp1) // use Bluestein
    {
    plan->blueplan=pfft_make_fftblue_plan(length);
    if (!plan->blueplan) return NULL;
    }
  else
    {
    plan->packplan=pfft_make_rfftp_plan(length);
    if (!plan->packplan) return NULL;
    }
  return plan;
  }

PFFT_WUR static int pfft_rfftblue_backward(pfft_fftblue_plan plan, pfft_real c[], pfft_real fct)
  {
  size_t n=plan->n;
  pfft_real *tmp = PFFT_SCRATCH_ALLOC(pfft_real,2*n);
  if (!tmp) return -1;
  tmp[0]=c[0];
  tmp[1]=0.f;
  memcpy (tmp+2,c+1, (n-1)*sizeof(pfft_real));
  if ((n&1)==0) tmp[n+1]=0.f;
  for (size_t m=2; m<n; m+=2)
    {
    tmp[2*n-m]=tmp[m];
    tmp[2*n-m+1]=-tmp[m+1];
    }
  if (pfft_fftblue_fft(plan,tmp,1,fct)!=0)
    { PFFT_SCRATCH_FREE(tmp); return -1; }
  for (size_t m=0; m<n; ++m)
    c[m] = tmp[2*m];
  PFFT_SCRATCH_FREE(tmp);
  return 0;
  }

PFFT_WUR static int pfft_rfftblue_forward(pfft_fftblue_plan plan, pfft_real c[], pfft_real fct)
  {
  size_t n=plan->n;
  pfft_real *tmp = PFFT_SCRATCH_ALLOC(pfft_real,2*n);
  if (!tmp) return -1;
  for (size_t m=0; m<n; ++m)
    {
    tmp[2*m] = c[m];
    tmp[2*m+1] = 0.f;
    }
  if (pfft_fftblue_fft(plan,tmp,-1,fct)!=0)
    { PFFT_SCRATCH_FREE(tmp); return -1; }
  c[0] = tmp[0];
  memcpy (c+1, tmp+2, (n-1)*sizeof(pfft_real));
  PFFT_SCRATCH_FREE(tmp);
  return 0;
  }

PFFT_WUR static int pfft_rfft_backward(pfft_rfft_plan plan, pfft_real c[], pfft_real fct)
  {
  if (plan->packplan)
    return pfft_rfftp_backward(plan->packplan,c,fct);
  return pfft_rfftblue_backward(plan->blueplan,c,fct);
  }

PFFT_WUR static int pfft_rfft_forward(pfft_rfft_plan plan, pfft_real c[], pfft_real fct)
  {
  if (plan->packplan)
    return pfft_rfftp_forward(plan->packplan,c,fct);
  return pfft_rfftblue_forward(plan->blueplan,c,fct);
  }
#pragma IMAGINET_FRAGMENT_END

#pragma IMAGINET_FRAGMENT_BEGIN "pfft_cfft_f32"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "pfft_cfft"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "pfft_plan_cache"
// In-place complex FFT of `length` interleaved [re, im] pairs, scaled by fct.
// forward != 0 computes exp(-2*pi*i*j*k/n), like numpy.fft.fft.
// The plan is built into plan_mem on first use; plan_mem must start zeroed.
// Returns 0, or -1 if plan_mem or scratch_mem is too small.
static int pfft_cfft_f32(float *data, size_t length, int forward, float fct,
  void *plan_mem, size_t plan_bytes, void *scratch_mem, size_t scratch_bytes)
  {
  pfft_plan_header *header = pfft_plan_header_of(plan_mem);
  pfft_arena scratch = { (unsigned char *)scratch_mem, scratch_bytes, 0, 0 };
  int result = -1;
  pfft_scratch_arena = &scratch;
  if (header->kind != PFFT_KIND_CFFT || header->length != length || header->built_at != plan_mem)
    {
    pfft_arena plan_arena = pfft_plan_arena_after_header(plan_mem, plan_bytes);
    pfft_plan_arena = &plan_arena;
    header->kind = 0;
    header->plan = pfft_make_cfft_plan(length);
    pfft_plan_arena = NULL;
    if (header->plan)
      {
      header->kind = PFFT_KIND_CFFT;
      header->length = (uint32_t)length;
      header->built_at = plan_mem;
      }
    }
  if (header->kind == PFFT_KIND_CFFT)
    result = forward ? pfft_cfft_forward((pfft_cfft_plan)header->plan, data, fct)
                     : pfft_cfft_backward((pfft_cfft_plan)header->plan, data, fct);
  pfft_scratch_arena = NULL;
  return result;
  }
#pragma IMAGINET_FRAGMENT_END

#pragma IMAGINET_FRAGMENT_BEGIN "pfft_rfft_f32"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "pfft_rfft"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "pfft_plan_cache"
// In-place real FFT of `length` samples, scaled by fct, in pocketfft's halfcomplex
// order: r0, r1, i1, r2, i2, ..., and r(n/2) last when n is even.
// forward != 0 turns samples into that spectrum, like numpy.fft.rfft; otherwise the
// spectrum is turned back into samples, unnormalised (numpy.fft.irfft uses fct = 1/n).
// The plan is built into plan_mem on first use; plan_mem must start zeroed.
// Returns 0, or -1 if plan_mem or scratch_mem is too small.
static int pfft_rfft_f32(float *data, size_t length, int forward, float fct,
  void *plan_mem, size_t plan_bytes, void *scratch_mem, size_t scratch_bytes)
  {
  pfft_plan_header *header = pfft_plan_header_of(plan_mem);
  pfft_arena scratch = { (unsigned char *)scratch_mem, scratch_bytes, 0, 0 };
  int result = -1;
  pfft_scratch_arena = &scratch;
  if (header->kind != PFFT_KIND_RFFT || header->length != length || header->built_at != plan_mem)
    {
    pfft_arena plan_arena = pfft_plan_arena_after_header(plan_mem, plan_bytes);
    pfft_plan_arena = &plan_arena;
    header->kind = 0;
    header->plan = pfft_make_rfft_plan(length);
    pfft_plan_arena = NULL;
    if (header->plan)
      {
      header->kind = PFFT_KIND_RFFT;
      header->length = (uint32_t)length;
      header->built_at = plan_mem;
      }
    }
  if (header->kind == PFFT_KIND_RFFT)
    result = forward ? pfft_rfft_forward((pfft_rfft_plan)header->plan, data, fct)
                     : pfft_rfft_backward((pfft_rfft_plan)header->plan, data, fct);
  pfft_scratch_arena = NULL;
  return result;
  }
#pragma IMAGINET_FRAGMENT_END
