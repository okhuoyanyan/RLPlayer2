#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <netfw.h>
#include <netlistmgr.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace mobile_firewall {
enum Blocked : unsigned { Tcp = 1, Udp = 2 };
inline constexpr unsigned discoveryPort = 1900;
inline constexpr uint32_t discoveryAddress = 0xeffffffa; // 239.255.255.250

struct Target {
    ULONG index{};
    uint32_t address{};
    unsigned prefix{};
    unsigned tcpPort{};
    bool discovery{};
    long profile{};
    ULONG type{};
    bool operator==(const Target&) const = default;
};
struct Rule {
    std::wstring application, localPorts, remotePorts, localAddresses, remoteAddresses, interfaceTypes;
    long profiles{}, protocol{};
    NET_FW_RULE_DIRECTION direction{};
    NET_FW_ACTION action{};
    bool enabled{};
};

inline std::wstring_view trim(std::wstring_view value) {
    const auto first = value.find_first_not_of(L" \t");
    if (first == value.npos) return {};
    return value.substr(first, value.find_last_not_of(L" \t") - first + 1);
}

inline bool equal(std::wstring_view left, std::wstring_view right) {
    return left.size() == right.size() && (left.empty() ||
        CompareStringOrdinal(left.data(), int(left.size()), right.data(), int(right.size()), TRUE) == CSTR_EQUAL);
}

template <class Match>
inline bool any_item(std::wstring_view list, Match match) {
    while (!list.empty()) {
        const auto comma = list.find(L',');
        if (match(trim(list.substr(0, comma)))) return true;
        if (comma == list.npos) break;
        list.remove_prefix(comma + 1);
    }
    return false;
}

inline bool number(std::wstring_view text, unsigned limit, unsigned& n) {
    n = 0;
    if (text.empty()) return false;
    for (const auto ch : text) {
        if (ch < L'0' || ch > L'9') return false;
        n = n * 10 + unsigned(ch - L'0');
        if (n > limit) return false;
    }
    return true;
}

inline bool port_matches(std::wstring_view list, unsigned port) {
    return list.empty() || any_item(list, [&](std::wstring_view item) {
        if (item == L"*") return true;
        const auto dash = item.find(L'-');
        unsigned first = 0, last = 0;
        if (!number(item.substr(0, dash), 65535, first)) return false;
        if (dash == item.npos) return port == first;
        return number(item.substr(dash + 1), 65535, last) && first <= port && port <= last;
    });
}

inline bool ipv4(std::wstring_view value, uint32_t& address) {
    IN_ADDR parsed{};
    if (InetPtonW(AF_INET, std::wstring(value).c_str(), &parsed) != 1) return false;
    address = ntohl(parsed.s_addr);
    return true;
}

inline bool address_matches(std::wstring_view list, uint32_t first, uint32_t last, bool localSubnet) {
    return list.empty() || any_item(list, [&](std::wstring_view item) {
        if (item == L"*" || (localSubnet && (equal(item, L"LocalSubnet") || equal(item, L"LocalSubnet4")))) return true;
        const auto slash = item.find(L'/'), dash = item.find(L'-');
        uint32_t begin = 0, end = 0;
        if (slash != item.npos) {
            uint32_t mask = 0;
            unsigned prefix = 0;
            const auto suffix = item.substr(slash + 1);
            if (!ipv4(item.substr(0, slash), begin)) return false;
            if (number(suffix, 32, prefix)) mask = prefix ? ~0u << (32 - prefix) : 0;
            else if (!ipv4(suffix, mask) || (~mask & (~mask + 1))) return false;
            begin &= mask;
            end = begin | ~mask;
        } else if (dash != item.npos) {
            if (!ipv4(item.substr(0, dash), begin) || !ipv4(item.substr(dash + 1), end)) return false;
        } else {
            if (!ipv4(item, begin)) return false;
            end = begin;
        }
        return begin <= first && last <= end;
    });
}

inline unsigned blocks(const Rule& rule, const Target& target, std::wstring_view program) {
    if (program.empty() || !equal(rule.application, program) || !rule.enabled ||
        rule.action != NET_FW_ACTION_BLOCK || rule.direction != NET_FW_RULE_DIR_IN ||
        !(target.profile & (NET_FW_PROFILE2_PRIVATE | NET_FW_PROFILE2_DOMAIN)) ||
        !(rule.profiles & target.profile) || !target.prefix || target.prefix >= 32 ||
        (!rule.remotePorts.empty() && trim(rule.remotePorts) != L"*")) return 0;
    const bool matchesInterface = rule.interfaceTypes.empty() || any_item(rule.interfaceTypes, [&](auto type) {
        return equal(type, L"All") || (target.type == IF_TYPE_IEEE80211 && equal(type, L"Wireless")) ||
            (target.type == IF_TYPE_ETHERNET_CSMACD && equal(type, L"Lan"));
    });
    const uint32_t mask = ~0u << (32 - target.prefix);
    if (!matchesInterface || !address_matches(rule.remoteAddresses, target.address & mask, target.address | ~mask, true)) return 0;
    const bool both = rule.protocol == NET_FW_IP_PROTOCOL_ANY;
    const bool tcp = (both || rule.protocol == NET_FW_IP_PROTOCOL_TCP) && target.tcpPort &&
        port_matches(rule.localPorts, target.tcpPort) && address_matches(rule.localAddresses, target.address, target.address, true);
    const bool udp = target.discovery && (both || rule.protocol == NET_FW_IP_PROTOCOL_UDP) &&
        port_matches(rule.localPorts, discoveryPort) && address_matches(rule.localAddresses, discoveryAddress, discoveryAddress, false);
    return (tcp ? Tcp : 0u) | (udp ? Udp : 0u);
}

using Microsoft::WRL::ComPtr;
struct Bstr {
    BSTR value{};
    ~Bstr() { SysFreeString(value); }
    std::wstring text() const { return value ? std::wstring(value, SysStringLen(value)) : std::wstring{}; }
};
struct Variant {
    VARIANT value{};
    ~Variant() { VariantClear(&value); }
    bool unrestricted() const {
        if (value.vt == VT_EMPTY || value.vt == VT_NULL) return true;
        if (!(value.vt & VT_ARRAY) || (value.vt & VT_BYREF) || !value.parray || SafeArrayGetDim(value.parray) != 1)
            return false;
        LONG first = 0, last = 0;
        return SUCCEEDED(SafeArrayGetLBound(value.parray, 1, &first)) &&
            SUCCEEDED(SafeArrayGetUBound(value.parray, 1, &last)) && last < first;
    }
};

inline std::wstring application_path(std::wstring_view raw) {
    raw = trim(raw);
    if (raw.size() >= 2 && raw.front() == L'"' && raw.back() == L'"') raw = raw.substr(1, raw.size() - 2);
    if (raw.empty()) return {};
    std::wstring path(raw);
    if (path.find(L'%') != path.npos) {
        std::wstring expanded(32768, L'\0');
        const auto count = ExpandEnvironmentStringsW(path.c_str(), expanded.data(), DWORD(expanded.size()));
        if (!count || count > expanded.size()) return {};
        expanded.resize(count - 1);
        path = std::move(expanded);
    }
    std::replace(path.begin(), path.end(), L'/', L'\\');
    if (path.starts_with(L"\\\\?\\UNC\\")) path.replace(0, 8, L"\\\\");
    else if (path.starts_with(L"\\\\?\\")) path.erase(0, 4);
    return path;
}

inline bool read_rule(INetFwRule& firewallRule, std::wstring_view program, Rule& rule) {
    VARIANT_BOOL enabled = VARIANT_FALSE;
    Bstr application;
    if (FAILED(firewallRule.get_ApplicationName(&application.value)) || !application.value) return false;
    rule.application = application_path(application.text());
    if (!equal(rule.application, program) ||
        FAILED(firewallRule.get_Enabled(&enabled)) || enabled != VARIANT_TRUE ||
        FAILED(firewallRule.get_Direction(&rule.direction)) || rule.direction != NET_FW_RULE_DIR_IN ||
        FAILED(firewallRule.get_Action(&rule.action)) || rule.action != NET_FW_ACTION_BLOCK ||
        FAILED(firewallRule.get_Profiles(&rule.profiles)) || FAILED(firewallRule.get_Protocol(&rule.protocol))) return false;
    rule.enabled = true;

    Bstr service, localPorts, remotePorts, local, remote, types;
    Variant interfaces;
    if (FAILED(firewallRule.get_ServiceName(&service.value)) || !service.text().empty() ||
        FAILED(firewallRule.get_Interfaces(&interfaces.value)) || !interfaces.unrestricted() ||
        FAILED(firewallRule.get_LocalAddresses(&local.value)) || FAILED(firewallRule.get_RemoteAddresses(&remote.value)) ||
        FAILED(firewallRule.get_InterfaceTypes(&types.value))) return false;
    if (rule.protocol != NET_FW_IP_PROTOCOL_ANY &&
        (FAILED(firewallRule.get_LocalPorts(&localPorts.value)) || FAILED(firewallRule.get_RemotePorts(&remotePorts.value)))) return false;
    ComPtr<INetFwRule3> advanced;
    long secure = 0;
    Bstr appPackage, localUser, remoteUser, remoteMachine;
    if (FAILED(firewallRule.QueryInterface(IID_PPV_ARGS(&advanced))) ||
        FAILED(advanced->get_SecureFlags(&secure)) || secure ||
        FAILED(advanced->get_LocalAppPackageId(&appPackage.value)) || !appPackage.text().empty() ||
        FAILED(advanced->get_LocalUserAuthorizedList(&localUser.value)) || !localUser.text().empty() ||
        FAILED(advanced->get_RemoteUserAuthorizedList(&remoteUser.value)) || !remoteUser.text().empty() ||
        FAILED(advanced->get_RemoteMachineAuthorizedList(&remoteMachine.value)) || !remoteMachine.text().empty()) return false;
    rule.localPorts = localPorts.text();
    rule.remotePorts = remotePorts.text();
    rule.localAddresses = local.text();
    rule.remoteAddresses = remote.text();
    rule.interfaceTypes = types.text();
    return true;
}

inline void load_network_profiles(std::vector<Target>& targets) {
    ComPtr<INetworkListManager> networkList;
    ComPtr<IEnumNetworkConnections> connections;
    if (FAILED(CoCreateInstance(__uuidof(NetworkListManager), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&networkList))) ||
        FAILED(networkList->GetNetworkConnections(&connections)) || !connections) return;
    for (ComPtr<INetworkConnection> connection; connections->Next(1, &connection, nullptr) == S_OK; connection.Reset()) {
        GUID adapterId{};
        ComPtr<INetwork> network;
        NLM_NETWORK_CATEGORY category{};
        VARIANT_BOOL connected = VARIANT_FALSE;
        if (FAILED(connection->get_IsConnected(&connected)) || connected != VARIANT_TRUE ||
            FAILED(connection->GetAdapterId(&adapterId)) || FAILED(connection->GetNetwork(&network)) || !network ||
            FAILED(network->GetCategory(&category))) continue;
        const long profile = category == NLM_NETWORK_CATEGORY_DOMAIN_AUTHENTICATED ? NET_FW_PROFILE2_DOMAIN :
            category == NLM_NETWORK_CATEGORY_PRIVATE ? NET_FW_PROFILE2_PRIVATE : NET_FW_PROFILE2_PUBLIC;
        for (auto& target : targets) {
            NET_LUID luid{};
            GUID interfaceId{};
            if (ConvertInterfaceIndexToLuid(target.index, &luid) == NO_ERROR &&
                ConvertInterfaceLuidToGuid(&luid, &interfaceId) == NO_ERROR && IsEqualGUID(interfaceId, adapterId))
                target.profile |= profile;
        }
    }
}

inline unsigned inspect(std::vector<Target> targets) {
    struct Apartment {
        HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
    } apartment;
    if (FAILED(apartment.result)) return 0;
    ComPtr<INetFwPolicy2> policy;
    long active = 0, enabledProfiles = 0;
    NET_FW_MODIFY_STATE modificationState{};
    if (FAILED(CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&policy))) ||
        FAILED(policy->get_CurrentProfileTypes(&active)) || FAILED(policy->get_LocalPolicyModifyState(&modificationState)) ||
        modificationState == NET_FW_MODIFY_STATE_GP_OVERRIDE) return 0;
    for (const auto profile : {NET_FW_PROFILE2_PRIVATE, NET_FW_PROFILE2_DOMAIN}) {
        VARIANT_BOOL enabled = VARIANT_FALSE;
        Variant excluded;
        if ((active & profile) && SUCCEEDED(policy->get_FirewallEnabled(profile, &enabled)) && enabled == VARIANT_TRUE &&
            SUCCEEDED(policy->get_ExcludedInterfaces(profile, &excluded.value)) && excluded.unrestricted()) enabledProfiles |= profile;
    }
    if (!enabledProfiles) return 0;
    // 不再走 NetworkListManager（NLA 在某些机器上会永久阻塞，导致界面一直“正在检查防火墙”）。
    // 直接按当前启用的防火墙配置文件展开目标；每个接口分别检查专用/域网络。
    std::vector<Target> activeTargets;
    for (const auto& target : targets) {
        for (const long profile : {NET_FW_PROFILE2_PRIVATE, NET_FW_PROFILE2_DOMAIN}) {
            if (!(enabledProfiles & profile)) continue;
            auto copy = target;
            copy.profile = profile;
            activeTargets.push_back(std::move(copy));
        }
    }
    targets = std::move(activeTargets);
    if (targets.empty()) return 0;

    std::wstring executable(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, executable.data(), DWORD(executable.size()));
    if (!length || length >= executable.size()) return 0;
    executable.resize(length);
    executable = application_path(executable);
    ComPtr<INetFwRules> rules;
    ComPtr<IUnknown> enumeration;
    ComPtr<IEnumVARIANT> entries;
    if (executable.empty() || FAILED(policy->get_Rules(&rules)) || !rules ||
        FAILED(rules->get__NewEnum(&enumeration)) || !enumeration || FAILED(enumeration.As(&entries))) return 0;
    unsigned result = 0;
    while (true) {
        Variant value;
        if (entries->Next(1, &value.value, nullptr) != S_OK) return result;
        ComPtr<INetFwRule> firewallRule;
        auto* entry = value.value.vt == VT_DISPATCH ? value.value.pdispVal :
            value.value.vt == VT_UNKNOWN ? value.value.punkVal : nullptr;
        Rule rule;
        if (!entry || FAILED(entry->QueryInterface(IID_PPV_ARGS(&firewallRule))) ||
            !read_rule(*firewallRule.Get(), executable, rule)) continue;
        for (const auto& target : targets) result |= blocks(rule, target, executable);
        if (result == (Tcp | Udp)) return result;
    }
}

struct Status { unsigned blocked{}; bool checking{}; bool timedOut{}; };
class Probe {
    using Clock = std::chrono::steady_clock;
    using Inspect = unsigned (*)(std::vector<Target>);
    struct Cache {
        std::mutex mutex;
        std::vector<Target> targets;
        Clock::time_point attempted{};
        Clock::time_point started{};
        uint64_t generation{};
        Status status{};
    };
    std::shared_ptr<Cache> cache = std::make_shared<Cache>();
    const Inspect read;
public:
    explicit Probe(Inspect inspectPolicy = inspect) : read(inspectPolicy) {}

    Status status(const std::vector<Target>& targets, bool requested, bool refresh) {
        const auto state = cache;
        std::lock_guard lock(state->mutex);
        const auto now = Clock::now();
        const bool same = state->targets == targets;
        if (state->status.checking) {
            if (now - state->started < std::chrono::seconds(3))
                return same ? state->status : Status{0, true, false};
            // 检查线程卡住（COM / 防火墙服务无响应等）：停止转圈，标记“无法确认”；
            // 同时让迟到的旧结果失效，避免它覆盖后续手动重试的状态。
            ++state->generation;
            state->attempted = now;
            state->status = {0, false, true};
            return state->status;
        }
        if (!requested || targets.empty()) return same && now - state->attempted < std::chrono::seconds(20)
            ? state->status : Status{};
        // 超时后不自动反复重试（每次重试都可能再卡住一个线程）；只有手动“重新检查”才重试。
        if (state->status.timedOut && !refresh) return state->status;
        const auto ttl = refresh ? std::chrono::seconds(2) : std::chrono::seconds(15);
        if (!refresh && same && now - state->attempted < ttl) return state->status;
        state->targets = targets;
        state->attempted = now;
        state->started = now;
        const auto generation = ++state->generation;
        state->status = {same ? state->status.blocked : 0u, true, false};
        try {
            std::thread([state, targets, generation, read = this->read] {
                unsigned found = 0;
                try { found = read(targets); } catch (...) { }
                std::lock_guard lock(state->mutex);
                if (generation != state->generation) return;
                state->attempted = Clock::now();
                state->status = {found, false, false};
            }).detach();
        } catch (...) { state->status = {}; }
        return state->status;
    }
};
}
