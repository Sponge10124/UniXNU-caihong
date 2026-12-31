#include "CaihongOpen.h"
#include "nw_control_endpoint.h"
extern void cai_station_trace(unsigned,int,unsigned);
static bool protected_join;
static u8 open_peer[ETH_ALEN];
static int open_request(struct net_device *dev, const struct ui_request *p) {
  psk_reset();
  protected_join=!!p->password_length;
  if (!dev || !dev->registered) return -ENODEV;
  struct cfg80211_registered_device *rdev=wiphy_to_rdev(dev->ieee80211_ptr->wiphy);
  memset(open_peer,0,sizeof(open_peer));
  if (p->operation==NW_CONTROL_DISCONNECT_REQUEST) {
    rtnl_lock(); dev_close(dev); rtnl_unlock();
    return 0;
  }
  cai_station_trace(301,!!p->password_length,p->has_bssid);
  if (!p->ssid_length) return -EINVAL;
  struct nw_bss_info candidate;
  int best=-200;
  unsigned freq=0, stale=0;
  for(int i=0;i<nw_wifi_bss_count();i++){
    if(nw_wifi_bss_get(i,&candidate) || candidate.ssid_len!=p->ssid_length ||
       memcmp(candidate.ssid,p->ssid,p->ssid_length) ||
       (p->has_bssid && !ether_addr_equal(candidate.bssid,p->bssid)))continue;
    if(!cai_bss_fresh(candidate.age_ms)){stale++;continue;}
    const u8 *rsn=cfg80211_find_ie(WLAN_EID_RSN,candidate.ie,candidate.ie_len);
    if(protected_join){
      if((candidate.caps & 0x13u)!=0x11 || !rsn || !psk_compatible(rsn,rsn[1]+2u))continue;
    } else if(!cai_open_eligible(candidate.caps,p->password_length,candidate.age_ms) ||
       cfg80211_find_ie(WLAN_EID_RSN,candidate.ie,candidate.ie_len) ||
       cfg80211_find_vendor_ie(WLAN_OUI_MICROSOFT,WLAN_OUI_TYPE_MICROSOFT_WPA,candidate.ie,candidate.ie_len))
      return -EINVAL;
    if(candidate.signal_dbm>best){
      if(protected_join)memcpy(keys.rsn,rsn,rsn[1]+2u);
      best=candidate.signal_dbm;freq=candidate.freq_mhz;
      ether_addr_copy(open_peer,candidate.bssid);
    }
  }
  struct ieee80211_channel *channel=freq?ieee80211_get_channel(&rdev->wiphy,freq):NULL;
  cai_station_trace(303,stale,freq);
  if(!channel || channel->flags & IEEE80211_CHAN_DISABLED || !is_valid_ether_addr(open_peer))return -ENOENT;
  struct cfg80211_connect_params params={
    .channel=channel,.bssid=open_peer,.ssid=p->ssid,.ssid_len=p->ssid_length,
    .auth_type=NL80211_AUTHTYPE_OPEN_SYSTEM,.privacy=false
  };
  if(protected_join){
    int rc=psk_start(dev,p,&params);
    if(rc){psk_reset();return rc;}
  }
  rtnl_lock();
  int result=dev_open(dev,NULL);
  cai_station_trace(304,result,0);
  if(!result){
    wiphy_lock(&rdev->wiphy);
    result=cfg80211_connect(rdev,dev,&params,NULL,NULL);
    cai_station_trace(305,result,0);
    wiphy_unlock(&rdev->wiphy);
  }
  rtnl_unlock();
  if(result)psk_reset();
  return result;
}
