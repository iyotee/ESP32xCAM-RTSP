// ONVIF WS-Discovery (UDP 3702): answers Probe messages with a ProbeMatch so
// NVRs/VMS can find the camera on the network automatically.
#pragma once

namespace onvifdiscovery {

bool begin();    // bind UDP 3702 and join the discovery multicast group
void onWifiUp(); // (re)join multicast group when STA gets an IP address
void poll();     // drain pending Probe messages
int fd();        // UDP socket fd for select(), or -1

}  // namespace onvifdiscovery
