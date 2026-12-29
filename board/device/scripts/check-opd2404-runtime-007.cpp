// Host-side tests of the state transitions actually compiled into both drivers.
#include <cassert>
#include <cstdio>
#include "OpdFrameState.h"
#include "WifiAwdlCore.h"

int main() {
    OpdRotationState r;
    assert(!r.canReuse(0));
    auto a = r.begin();
    assert(!r.canReuse(1));
    assert(r.finish(a, 1, 1, true));
    assert(r.canReuse(1) && !r.canReuse(2));
    auto b = r.begin();
    auto c = r.begin();
    assert(!r.finish(b, 2, 2, true) && !r.canReuse(2));
    assert(r.finish(c, 2, 2, true) && r.canReuse(2));
    assert(!r.finish(b, 2, 2, false) && r.canReuse(2));
    assert(r.finish(r.begin(), 2, 2, false) && !r.canReuse(2));
    assert(r.finish(r.begin(), 2, 3, true) && !r.canReuse(3));
    assert(opdPosterPass(3000,2120,2) && opdPosterPass(2120,3000,2));
    assert(!opdPosterPass(2120,3000,1) && !opdPosterPass(3000,2120,3) && !opdPosterPass(2120,2999,2));
    puts("PASS rotation retirement, failed stores, generation/seed changes and poster geometry");

    static sheng_awdl_ioctl_state st;
    sheng_awdl_ops ops{};
    const uint8_t mac[6] = {2,0,0,0,0,1};
    sheng_awdl_state_init(&st,mac);
    const int peer = SHENG_A80211_AWDL_PEER_SVC_REQ;
    auto refresh=[&](int type,int wasOn){return sheng_awdl_restore_after_set(&st,0,1,0,type,wasOn);};
    assert(!refresh(peer,0));
    st.active_service_count=1;
    sheng_awdl_sync_hardware(&st,&ops);
    assert(st.sync_enabled && refresh(peer,0) && refresh(SHENG_A80211_AWDL_ADVERTISERS,1));
    assert(!sheng_awdl_restore_after_set(&st,0,0,0,peer,0));
    assert(!sheng_awdl_restore_after_set(&st,0,1,22,peer,0));
    assert(!sheng_awdl_restore_after_set(&st,1,1,0,peer,0));
    st.oper_mode=SHENG_AWDL_OPER_MODE_SUSPENDED;
    assert(!refresh(peer,1));
    st.oper_mode=SHENG_AWDL_OPER_MODE_AUTO;
    sheng_awdl_handle_radio_power(&st,&ops,0);
    assert(!refresh(peer,0) && !refresh(SHENG_A80211_POWER,0) && !st.sync_enabled);
    sheng_awdl_handle_radio_power(&st,&ops,1);
    assert(refresh(SHENG_A80211_POWER,0) && !refresh(peer,0));
    st.peer_traffic_active=1;
    sheng_awdl_sync_hardware(&st,&ops);
    assert(refresh(SHENG_A80211_AWDL_PEER_TRAFFIC,0));
    st.peer_traffic_active=0;
    sheng_awdl_sync_hardware(&st,&ops);
    assert(!refresh(SHENG_A80211_AWDL_PEER_TRAFFIC,1));
    puts("PASS AWDL service demand, GET/error, suspension, radio sleep/wake and traffic end");

    static sheng_awdl_nodes nodes;
    static nw_wifi_awdl_status status;
    status.enabled=1;
    status.peer_count=1;
    memcpy(status.peers[0].mac,mac,6);
    sheng_awdl_node_event event{};
    auto take=[&](){return sheng_awdl_nodes_take_events(&nodes,&event,1);};
    sheng_awdl_nodes_update(&nodes,&status);
    assert(!take()); // an unsolicited peer never opens a route
    sheng_awdl_nodes_ppp_done(&nodes,mac);
    for (int i=0;i<3;++i) {
        assert(take()==1 && event.kind==SHENG_AWDL_NODE_PRESENT);
        sheng_awdl_node_result(&nodes,&event,0);
        sheng_awdl_nodes_update(&nodes,&status);
    }
    assert(!take()); // retry budget exhausted
    sheng_awdl_nodes_ppp_done(&nodes,mac);
    assert(take());
    auto prior=event;
    sheng_awdl_nodes_clear(&nodes);
    assert(take() && event.kind==SHENG_AWDL_NODE_ABSENT);
    sheng_awdl_nodes_ppp_done(&nodes,mac);
    assert(take() && event.ticket!=prior.ticket);
    sheng_awdl_node_result(&nodes,&prior,0);
    assert(nodes.node[0].ticket==event.ticket);
    sheng_awdl_node_result(&nodes,&event,1);
    sheng_awdl_nodes_update(&nodes,&status);
    assert(!take());
    status.peer_count=0;
    sheng_awdl_nodes_update(&nodes,&status);
    assert(take() && event.kind==SHENG_AWDL_NODE_ABSENT);
    status.enabled=0;
    sheng_awdl_nodes_update(&nodes,&status);
    assert(!take() && !nodes.node[0].in_use);
    nodes.event_count=SHENG_AWDL_MAX_NODE_EVENTS;
    sheng_awdl_nodes_ppp_done(&nodes,mac);
    assert(!nodes.node[0].announced && nodes.event_drops==1);
    puts("PASS AWDL scoped neighbour bounded retries, stale callbacks, withdrawal and queue saturation");
}
