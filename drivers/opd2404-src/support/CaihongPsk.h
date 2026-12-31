// WPA2-Personal CCMP station subset, adapted from Ath12kWifi src/nw_sta.c.
// Only the board worker touches this state. PMF-required and SAE-only APs are unsupported.
#pragma once
#include "nw_crypto.h"
static const u8 client_rsn[]={48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};
static int psk_compatible(const u8 *ie, size_t length){
  if(!ie || length<20 || ie[0]!=48 || ie[1]+2u!=length ||
     memcmp(ie+2,client_rsn+2,6))return 0;
  unsigned pos=8;
  for(unsigned list=0;list<2;list++){
    if(pos+2>length)return 0;
    unsigned n=ie[pos]+256u*ie[pos+1],match=0;pos+=2;
    if(!n || n>(length-pos)/4)return 0;
    for(unsigned j=0;j<n;j++,pos+=4)
      if(!memcmp(ie+pos,client_rsn+(list?16:10),4))match=1;
    if(!match)return 0;
  }
  if(pos==length)return 1;
  return length>=pos+2 && !(ie[pos]&0x40);
}
struct eapol_key { u8 ver, type, len[2]; u8 desc; u8 info[2]; u8 keylen[2]; u8 replay[8]; u8 nonce[32]; u8 iv[16]; u8 rsc[8]; u8 id[8]; u8 mic[16]; u8 datalen[2]; u8 data[]; } __attribute__((packed));
struct cai_keys {
  u8 pmk[32],ptk[48],anonce[32],snonce[32],ap[6],sta[6],replay[8],gtk[16];
  u8 rsn[257];
  unsigned stage;
};
static void psk_derive(struct cai_keys *s){
  u8 data[76];
  int ordered=memcmp(s->ap,s->sta,6)<0;
  memcpy(data,ordered?s->ap:s->sta,6);
  memcpy(data+6,ordered?s->sta:s->ap,6);
  ordered=memcmp(s->anonce,s->snonce,32)<0;
  memcpy(data+12,ordered?s->anonce:s->snonce,32);
  memcpy(data+44,ordered?s->snonce:s->anonce,32);
  nw_prf(s->pmk,32,"Pairwise key expansion",data,sizeof(data),s->ptk,384);
  memzero_explicit(data,sizeof(data));
}
static unsigned psk_response(struct cai_keys *s,struct eapol_key *out,const struct eapol_key *in,unsigned message){
  unsigned extra=message==2?sizeof(client_rsn):0;
  unsigned n=sizeof(*out)+extra;
  memset(out,0,n);
  out->ver=2;out->type=3;out->desc=2;out->len[1]=n-4;
  out->info[0]=message==2?1:3;
  out->info[1]=message==6?2:10;
  memcpy(out->replay,in->replay,8);
  if(extra){
    memcpy(out->nonce,s->snonce,32);
    out->datalen[1]=extra;
    memcpy(out->data,client_rsn,extra);
  }
  u8 h[20];
  nw_hmac_sha1(s->ptk,16,(u8*)out,n,h);
  memcpy(out->mic,h,16);memzero_explicit(h,sizeof(h));
  return n;
}
// Return the reply number only after validating the incoming message.
// Never reinstall a key upon retransmission.
static int psk_receive(struct cai_keys *s,struct eapol_key *k,unsigned n,u8 *plain,
                       const u8 **gtk,unsigned *index){
  *gtk=NULL;
  if(n<sizeof(*k)|| n>1024 || k->type!=3 || k->desc!=2 || !k->ver || k->ver>3 ||
     4u+256u*k->len[0]+k->len[1]!=n || sizeof(*k)+256u*k->datalen[0]+k->datalen[1]!=n)return 0;
  unsigned flags=256u*k->info[0]+k->info[1];
  int order=memcmp(k->replay,s->replay,8);
  if(flags==0x008a){
    if(!s->stage || s->stage>2 || k->keylen[0] || k->keylen[1]!=16)return 0;
    if(s->stage==2 && (order<0 || memcmp(s->anonce,k->nonce,32)))return 0;
    if(s->stage==1){
      memcpy(s->anonce,k->nonce,32);
      psk_derive(s);
      memzero_explicit(s->pmk,sizeof(s->pmk));
      s->stage=2;
    }
    memcpy(s->replay,k->replay,8);
    return 2;
  }
  int pair=flags==0x13ca;
  if((!pair && flags!=0x1382) || s->stage<2 || order<0 ||
     (!pair && s->stage!=4) || (s->stage==2 && !order) ||
     (pair && (memcmp(k->nonce,s->anonce,32)|| k->keylen[0] || k->keylen[1]!=16)))return 0;
  u8 mic[16],h[20];memcpy(mic,k->mic,16);memset(k->mic,0,16);
  nw_hmac_sha1(s->ptk,16,(u8*)k,n,h);
  volatile unsigned diff=0;
  for(unsigned i=0;i<16;i++)diff|=mic[i]^h[i];
  memzero_explicit(h,sizeof(h));memcpy(k->mic,mic,16);
  if(diff)return 0;
  unsigned d=n-sizeof(*k);
  if(d<24 || (d&7) || nw_aes_unwrap(s->ptk+16,k->data,d,plain))return 0;
  unsigned end=d-8,pos=0,rsn=0;
  const u8 *group=NULL;
  while(pos<end){
    const u8 *ie=plain+pos;
    if(ie[0]==221 && (end-pos==1 || ie[1]==0))break;
    if(end-pos<2 || ie[1]+2u>end-pos)return 0;
    if(ie[0]==48){
      if(rsn++ || ie[1]!=s->rsn[1] || memcmp(ie,s->rsn,ie[1]+2u))return 0;
    }
    if(ie[0]==221 && ie[1]>=4 && !memcmp(ie+2,"\x00\x0f\xac\x01",4)){
      if(group || ie[1]!=22)return 0;
      *index=ie[6]&3;group=ie+8;
    }
    pos+=ie[1]+2u;
  }
  if(!group || (pair && !rsn))return 0;
  if(s->stage==4 && pair && memcmp(group,s->gtk,16))return 0;
  if(s->stage!=4 || memcmp(group,s->gtk,16)){
    if(!order)return 0;
    *gtk=group;
  }
  return pair?4:6;
}
