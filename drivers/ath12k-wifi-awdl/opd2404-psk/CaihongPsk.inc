#include "cfg80211/rdev-ops.h"
#include "cfg80211/trace.h"
#include "nw_crypto.c"
#include "CaihongPsk.h"

extern void read_random(void *,unsigned);
static struct cai_keys keys;
static struct { unsigned length; u8 body[1024]; } eap;
static spinlock_t eap_lock;
static u8 accepting_peer[6];

static void psk_reset(void){
  lx_shared_spin_lock(&eap_lock);
  memset(accepting_peer,0,6);
  memzero_explicit(&eap,sizeof(eap));
  lx_shared_spin_unlock(&eap_lock);
  memzero_explicit(&keys,sizeof(keys));
}

bool cai_client_input(const u8 *src,struct sk_buff *skb){
  if(skb->len<sizeof(struct eapol_key) || skb->len>sizeof(eap.body))return false;
  bool accepted=false;
  lx_shared_spin_lock(&eap_lock);
  if(!eap.length && is_valid_ether_addr(src) && ether_addr_equal(accepting_peer,src) &&
     !skb_copy_bits(skb,0,eap.body,skb->len)){
    eap.length=skb->len;accepted=true;
  }
  lx_shared_spin_unlock(&eap_lock);
  return accepted;
}
static int psk_start(struct net_device *dev,const struct ui_request *p,struct cfg80211_connect_params *params){
  if(p->password_length<8 || p->password_length>64 || !keys.rsn[1])return -EINVAL;
  if(p->password_length==64){
    for(unsigned i=0;i<64;i++){
      unsigned c=(u8)p->password[i];
      if(c>='0' && c<='9') c-='0';
      else if(c>='a' && c<='f') c=c-'a'+10;
      else return -EINVAL;
      keys.pmk[i/2]=(keys.pmk[i/2]<<4)|c;
    }
  } else nw_pbkdf2_sha1(p->password,p->password_length,p->ssid,p->ssid_length,4096,keys.pmk,32);
  read_random(keys.snonce,sizeof(keys.snonce));
  memcpy(keys.ap,params->bssid,6);memcpy(keys.sta,dev->dev_addr,6);
  params->privacy=true;params->ie=client_rsn;params->ie_len=sizeof(client_rsn);
  params->mfp=NL80211_MFP_NO;
  params->crypto.wpa_versions=NL80211_WPA_VERSION_2;
  params->crypto.cipher_group=WLAN_CIPHER_SUITE_CCMP;
  params->crypto.n_ciphers_pairwise=1;
  params->crypto.ciphers_pairwise[0]=WLAN_CIPHER_SUITE_CCMP;
  params->crypto.n_akm_suites=1;
  params->crypto.akm_suites[0]=WLAN_AKM_SUITE_PSK;
  params->crypto.control_port=true;
  params->crypto.control_port_ethertype=cpu_to_be16(ETH_P_PAE);
  params->crypto.control_port_no_encrypt=true;
  params->crypto.control_port_over_nl80211=true;
  params->crypto.control_port_no_preauth=true;
  keys.stage=1;
  lx_shared_spin_lock(&eap_lock);
  memcpy(accepting_peer,keys.ap,6);
  lx_shared_spin_unlock(&eap_lock);
  return 0;
}
static int psk_install(struct cfg80211_registered_device *r,struct net_device *dev,
                       unsigned idx,bool pair,const u8 *key,const u8 *seq){
  struct key_params params={.cipher=WLAN_CIPHER_SUITE_CCMP,.mode=NL80211_KEY_RX_TX,
    .key=(u8*)key,.key_len=16,.seq=(u8*)seq,.seq_len=seq?6:0};
  if(!r->ops->add_key || !cfg80211_valid_key_idx(r,idx,pair) ||
     cfg80211_validate_key_settings(r,&params,idx,pair,pair?keys.ap:NULL))return -EINVAL;
  return rdev_add_key(r,dev,-1,idx,pair,pair?keys.ap:NULL,&params);
}
static int psk_step(struct net_device *dev,struct eapol_key *frame,unsigned len,u8 *plain){
  struct cfg80211_registered_device *r=wiphy_to_rdev(dev->ieee80211_ptr->wiphy);
  const u8 *gtk=NULL;
  unsigned idx=0;
  int response=psk_receive(&keys,frame,len,plain,&gtk,&idx);
  cai_station_trace(310,response,keys.stage);
  if(!response)return 0;
  u8 bytes[sizeof(struct eapol_key)+sizeof(client_rsn)];
  unsigned size=psk_response(&keys,(void*)bytes,frame,response);
  u64 cookie=0;
  rtnl_lock();wiphy_lock(&r->wiphy);
  int rc=-ENOTCONN;
  if(!dev->ieee80211_ptr->connected || !ether_addr_equal(dev->ieee80211_ptr->u.client.connected_addr,keys.ap) ||
     !r->ops->tx_control_port || !r->ops->change_station)goto out;
  rc=rdev_tx_control_port(r,dev,bytes,size,keys.ap,cpu_to_be16(ETH_P_PAE),response!=6,-1,&cookie);
  cai_station_trace(311,rc,response);
  if(rc || response==2)goto out;
  if(keys.stage==2){
    if(!gtk){rc=-EINVAL;goto out;}
    rc=psk_install(r,dev,0,true,keys.ptk+32,NULL);
    cai_station_trace(312,rc,0);
    if(rc)goto out;
  }
  if(gtk){
    rc=psk_install(r,dev,idx,false,gtk,frame->rsc);
    cai_station_trace(313,rc,idx);
    if(rc)goto out;
    memcpy(keys.gtk,gtk,16);
  }
  if(keys.stage==2){
    struct station_parameters params={.listen_interval=-1,.support_p2p_ps=-1,
      .sta_flags_mask=BIT(NL80211_STA_FLAG_AUTHORIZED),.sta_flags_set=BIT(NL80211_STA_FLAG_AUTHORIZED)};
    rc=rdev_change_station(r,dev,keys.ap,&params);
    cai_station_trace(314,rc,0);
    if(rc)goto out;
    keys.stage=4;
  }
  memcpy(keys.replay,frame->replay,8);
out:
  wiphy_unlock(&r->wiphy);rtnl_unlock();
  memzero_explicit(bytes,sizeof(bytes));
  return rc;
}
static void psk_poll(struct net_device *dev){
  if(!keys.stage)return;
  lx_shared_spin_lock(&boundary_lock);
  bool active=status.state>=NW_STA_AUTH && !radio.pending && ui.operation!=NW_CONTROL_DISCONNECT_REQUEST && ui.operation!=NW_CONTROL_JOIN_REQUEST;
  lx_shared_spin_unlock(&boundary_lock);
  if(!active || !dev){psk_reset();return;}
  if(!dev->ieee80211_ptr->connected)return;
  if(!READ_ONCE(eap.length))return;
  u8 *buf=kmalloc(2048,GFP_KERNEL);
  if(!buf)return;
  lx_shared_spin_lock(&eap_lock);
  unsigned n=eap.length;memcpy(buf,eap.body,n);
  memzero_explicit(&eap,sizeof(eap));
  lx_shared_spin_unlock(&eap_lock);
  int result=psk_step(dev,(void*)buf,n,buf+1024);
  memzero_explicit(buf,2048);kfree(buf);
  if(result){
    bool joined=keys.stage==4;
    nw_wifi_disconnect();
    if(joined){if(nw_events.link_lost)nw_events.link_lost(WLAN_REASON_UNSPECIFIED);}
    else if(nw_events.connect_done)nw_events.connect_done(NW_RES_FAILED);
  }
}
