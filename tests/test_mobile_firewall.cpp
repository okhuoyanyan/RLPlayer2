#include "net/mobile_firewall.h"

#include <atomic>
#include <iostream>
#include <stdexcept>

using namespace mobile_firewall;

void require(bool result, const char* caseName) {
    if (!result) throw std::runtime_error(caseName);
}

std::atomic<bool> release_probe{false};
std::atomic<unsigned> probes{0};

unsigned fake_policy(std::vector<Target>) {
    ++probes;
    while (!release_probe) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return Tcp | Udp;
}

void verify_cache(const Target& wifi) {
    Probe probe(fake_policy);
    const std::vector<Target> targets{wifi};
    require(!probe.status(targets, false, false).checking && probes == 0, "closed panel started firewall query");
    require(probe.status(targets, true, false).checking, "query must return before the firewall read finishes");
    for (int i = 0; i < 12; ++i)
        require(probe.status(targets, true, i == 0).checking, "duplicate poll attempted another query");
    release_probe = true;
    Status state;
    const auto wait_result = [&](const std::vector<Target>& inputs) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        do {
            state = probe.status(inputs, true, false);
            if (state.checking) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        } while (state.checking && std::chrono::steady_clock::now() < deadline);
    };
    wait_result(targets);
    require(probes == 1 && state.blocked == (Tcp | Udp), "UI polls did not share cached result");
    auto replacement = wifi;
    replacement.tcpPort++;
    require(probe.status({replacement}, true, false).blocked == 0, "new listener inherited an old port's result");
    wait_result({replacement});
    require(probes == 2 && state.blocked == (Tcp | Udp), "new listener did not get a fresh scan");
}

int main() try {
    const std::wstring current = LR"(C:\RLPlayer\3.5.8\rtaweb.exe)";
    Rule rule{};
    rule.application = LR"(c:\rlplayer\3.5.8\RTAWEB.exe)";
    rule.direction = NET_FW_RULE_DIR_IN;
    rule.action = NET_FW_ACTION_BLOCK;
    rule.enabled = true;
    rule.profiles = NET_FW_PROFILE2_PRIVATE;
    rule.protocol = NET_FW_IP_PROTOCOL_TCP;
    rule.localPorts = L"40000-41000";
    rule.remotePorts = L"*";
    rule.localAddresses = L"192.168.73.112";
    rule.remoteAddresses = L"192.168.73.0/255.255.255.0";
    rule.interfaceTypes = L"Wireless";
    const Target wifi{4, 0xc0a84970u, 24, 40633, true, NET_FW_PROFILE2_PRIVATE, IF_TYPE_IEEE80211};
    require(blocks(rule, wifi, current) == Tcp, "exact installed binary and current LAN TCP");
    auto changed = rule;
    changed.application = LR"(C:\RLPlayer\3.5.7\rtaweb.exe)";
    require(!blocks(changed, wifi, current), "different installed path must not count");
    changed = rule;
    changed.enabled = false;
    require(!blocks(changed, wifi, current), "disabled rule");
    changed = rule;
    changed.action = NET_FW_ACTION_ALLOW;
    require(!blocks(changed, wifi, current), "allow rule");
    changed = rule;
    changed.direction = NET_FW_RULE_DIR_OUT;
    require(!blocks(changed, wifi, current), "outbound rule");
    changed = rule;
    changed.localPorts = L"40800-41000";
    require(!blocks(changed, wifi, current), "unrelated port");
    changed = rule;
    changed.localAddresses = L"192.168.73.110";
    require(!blocks(changed, wifi, current), "unrelated local address");
    changed = rule;
    changed.remoteAddresses = L"192.168.73.101/32";
    require(!blocks(changed, wifi, current), "an unknown phone may not match a single IPv4 address");
    changed = rule;
    changed.interfaceTypes = L"Lan";
    require(!blocks(changed, wifi, current), "wired-only rule on Wi-Fi");
    changed = rule;
    changed.remotePorts = L"40000";
    require(!blocks(changed, wifi, current), "rule limited to a remote source port");
    changed = rule;
    changed.profiles = NET_FW_PROFILE2_PUBLIC;
    require(!blocks(changed, wifi, current), "public profile does not match private adapter");
    auto public_wifi = wifi;
    public_wifi.profile = NET_FW_PROFILE2_PUBLIC;
    require(!blocks(changed, public_wifi, current), "public adapter deliberately ignored");
    changed = rule;
    changed.protocol = NET_FW_IP_PROTOCOL_UDP;
    changed.localPorts = L"1900";
    changed.localAddresses = L"239.255.255.250";
    changed.remoteAddresses = L"LocalSubnet";
    require(blocks(changed, wifi, current) == Udp, "SSDP multicast target and local subnet");
    auto no_discovery = wifi;
    no_discovery.discovery = false;
    require(!blocks(changed, no_discovery, current), "multicast socket did not subscribe on this adapter");
    changed = rule;
    changed.protocol = NET_FW_IP_PROTOCOL_ANY;
    changed.localAddresses = changed.remoteAddresses = L"*";
    changed.localPorts = changed.remotePorts = L"";
    require(blocks(changed, wifi, current) == (Tcp | Udp), "Windows program block on any protocol");
    changed.profiles = NET_FW_PROFILE2_DOMAIN;
    auto domain = wifi;
    domain.profile = NET_FW_PROFILE2_DOMAIN;
    require(blocks(changed, domain, current) == (Tcp | Udp), "domain profile match");
    verify_cache(wifi);
    std::cout << "RLNET_FIREWALL_MATCH_PASS cache=true async=true\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
