# Home Assistant and the network

What has to be enabled so that Home Assistant finds the border router and can
reach Thread devices through it. Two situations: both on one network, or
separated by a router, for example an IoT VLAN and a LAN VLAN.

Everything marked *verified* was done with this firmware, OpenWrt as the router
and Home Assistant in a container on a NixOS host in the LAN VLAN. The OpenWrt
and NixOS lines are examples; the requirements are the same everywhere.

## What Home Assistant needs

| Path | Used for | Requires |
| --- | --- | --- |
| Home Assistant → device, TCP 80 | the REST API: adding the integration, reading the Thread credentials | a route and port 80 open, and Home Assistant's IPv4 address on the access list of the device when one is set. Home Assistant always connects first, so replies through a stateful firewall are fine |
| Device's mDNS → Home Assistant | the list of border routers in the Thread panel | multicast, which stays on its own network |
| Home Assistant → Thread devices, IPv6 | commissioning and using Matter-over-Thread devices | routes to the Thread prefixes through the border router. There is no IPv4 path to the devices |

## On one network

Nothing has to be configured: mDNS is received directly, and the border router
announces the routes to its Thread network itself. This is the setup the
upstream [Home Assistant codelab](../../docs/en/codelab/home_assistant.rst)
assumes. *(Not tested with this firmware.)*

Home Assistant's host still has to accept incoming UDP 5353, and a container
has to share its host's network.

## Separated by a router

Each path needs something enabled. The numbers match the OpenWrt example.

**1. ICMPv6 into the router, from the device's network.** A firewall zone that
rejects unsolicited input drops the neighbour discovery replies of its devices,
and the router can no longer reach any of them over IPv6, although they still
get addresses. Neighbour solicitation and advertisement, destination
unreachable, packet too big, time exceeded, parameter problem and echo request
have to be accepted. *verified*

**2. Routes to the Thread prefixes.** On the router, two static IPv6 routes via
the border router's address from the router's own prefix on the Wi-Fi network:

- the OMR prefix, from which Thread devices take addresses for the world beyond
  their network: `ot br omrprefix` on the console;
- the mesh-local prefix: the first four groups of the `…:0:ff:fe00:…` addresses
  in `ot ipaddr`, written as `<groups>::/64`.

`ot ip print` lists the device's addresses. Under `st` is its Wi-Fi side: a
`fe80::` address, one from the router's prefix, and one from a prefix that the
device announces itself. Only the one from the router's prefix can serve as
gateway, because the router does not know the device's own prefix. It consists
of the prefix and the device's MAC and stays the same as long as the prefix
does. Both Thread prefixes change when a new Thread network is formed.
*verified*

**3. A path from Home Assistant's network to those routes.** Devices there only
hand Thread addresses to the router when it announces itself as their IPv6
default router, or when they have their own static routes. *verified*

**4. ICMPv6 error messages from the device's network to Home Assistant's.**
Thread uses an MTU of 1280. Without "packet too big" and the other errors,
large packets between Home Assistant and the devices can stall. *(Rule in
place; its effect was not tested on its own.)*

**5. An mDNS reflector between both networks, with IPv6 enabled.** The router
then has to accept UDP 5353 from the device's network. *verified* The border
router's mDNS answered over IPv6 only here, so keep IPv6 on.

**6. On Home Assistant's host:**

- incoming UDP 5353 allowed by the host firewall, *verified*;
- IPv6 enabled, so that the default route from item 3 is accepted;
- a container runs on the host's network (`--network=host`); otherwise it gets
  neither multicast nor IPv6.

**7. Home Assistant's network → the device's network** allowed for IPv6 (Matter
uses port 5540).

## Symptoms

| Symptom | Cause | Fix |
| --- | --- | --- |
| Thread panel: *"No border routers were found. Check your border router is configured correctly or reset it to factory settings."* | Home Assistant reaches the device, it shows the network name, but has not received the device's mDNS announcement | items 5 and 6. **Reset border router** does not help: it creates a new Thread network |
| The device has an IPv6 address but never appears in the DHCPv6 leases | none. It configures the address from the router's advertisement and has no DHCPv6 client | none |
| IPv4 to the device works, IPv6 fails with "No route to host" after about 3 s | the router cannot resolve the device over IPv6 | item 1 |
| Thread addresses are "Network is unreachable" at once, on Home Assistant's network | its devices do not know that the router leads there | item 3 |
| Web UI and `ot ipaddr` show only addresses the router does not know | they list the Thread side of the device | `ot ip print` for the Wi-Fi side |

## Check from a computer on Home Assistant's network

```
curl -g -6 'http://[<wifi-ipv6>]/node/state'      # "leader": IPv6 to the device
curl -g -6 'http://[<thread-ipv6>]/node/state'    # "leader": the routes to the Thread prefix
avahi-browse -rt _meshcop._udp                    # the device's mDNS announcement
```

`<wifi-ipv6>` is the device's address from the router's prefix, `<thread-ipv6>`
any of its addresses under `ot` in `ot ip print` without `0:ff:fe00` in it.

The two `curl` checks use the web server over IPv6. With an access list on the
device (`web`, step 5 of the quick start in
[the README](README_esp32c6.md)) the web server refuses IPv6, so run them
before adding addresses to the list, or after `web clear`.

## Example: OpenWrt

IoT zone `iot` on interface `br-iot`, LAN zone `lan` on `br-lan`, and the IoT
network's logical interface `iot`. Replace to match, and fill in the two
prefixes and the address from item 2.

```
# 1. ICMPv6 from the IoT zone to the router
uci add firewall rule
uci set firewall.@rule[-1].name='Allow-ICMPv6-IoT'
uci set firewall.@rule[-1].src='iot'
uci set firewall.@rule[-1].proto='icmp'
uci set firewall.@rule[-1].family='ipv6'
uci set firewall.@rule[-1].target='ACCEPT'
for t in neighbour-solicitation neighbour-advertisement destination-unreachable \
         packet-too-big time-exceeded parameter-problem echo-request; do
  uci add_list firewall.@rule[-1].icmp_type="$t"
done

# 4. ICMPv6 errors from IoT to LAN
uci add firewall rule
uci set firewall.@rule[-1].name='Allow-ICMPv6-Errors-IoT-to-LAN'
uci set firewall.@rule[-1].src='iot'
uci set firewall.@rule[-1].dest='lan'
uci set firewall.@rule[-1].proto='icmp'
uci set firewall.@rule[-1].family='ipv6'
uci set firewall.@rule[-1].target='ACCEPT'
for t in packet-too-big time-exceeded destination-unreachable; do
  uci add_list firewall.@rule[-1].icmp_type="$t"
done

# 5. mDNS from the IoT zone to the router
uci add firewall rule
uci set firewall.@rule[-1].name='Allow-mDNS-IoT'
uci set firewall.@rule[-1].src='iot'
uci set firewall.@rule[-1].proto='udp'
uci set firewall.@rule[-1].dest_port='5353'
uci set firewall.@rule[-1].target='ACCEPT'
uci commit firewall
/etc/init.d/firewall restart

# 2. routes to the Thread prefixes
for p in <omr-prefix> <mesh-local-prefix>; do
  uci add network route6
  uci set network.@route6[-1].interface='iot'
  uci set network.@route6[-1].target="$p"
  uci set network.@route6[-1].gateway='<wifi-ipv6>'
done
uci commit network
/etc/init.d/network reload

# 3. announce the router as IPv6 default router on the LAN, without an IPv6 uplink
uci set dhcp.lan.ra_default='2'    # current releases; '1' where the choice is automatic, off, on
uci commit dhcp
/etc/init.d/odhcpd restart
```

Item 5 also needs the reflector itself: install `avahi-nodbus-daemon` (named
`avahi-daemon` on older releases) and edit `/etc/avahi/avahi-daemon.conf`:

```
[server]
use-ipv6=yes
allow-interfaces=br-lan,br-iot
[reflector]
enable-reflector=yes
```

Then `/etc/init.d/avahi-daemon restart`. The interface list matters: without it
the announcements are reflected to every interface, including the WAN.

`uci set firewall.@rule[-1]` on its own would overwrite the last existing rule;
the `uci add` line before it is what makes these rules new.

## Example: NixOS, Home Assistant's host

Permanent, in the configuration:

```
networking.firewall.allowedUDPPorts = [ 5353 ];
```

Temporary, without a rebuild; lost when the firewall service restarts:

```
sudo iptables  -I nixos-fw 1 -p udp --dport 5353 -j nixos-fw-accept
sudo ip6tables -I nixos-fw 1 -p udp --dport 5353 -j nixos-fw-accept
```

## Not verified

- Commissioning a Thread device from Home Assistant across a router. Device
  discovery during commissioning is multicast too and may need further
  forwarding.
- Reaching a real Thread device from Home Assistant's network. The border
  router's own Thread addresses respond, which shows the path up to it.
- Home Assistant and the border router on one network.
