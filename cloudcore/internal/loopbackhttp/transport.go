// SPDX-License-Identifier: GPL-3.0-or-later
package loopbackhttp

import (
	"context"
	"errors"
	"net"
	"net/http"
	"net/netip"
	"os"
	"strings"
	"time"
)

// Enabled reports whether this process is restricted to local network fixtures.
func Enabled() bool { return os.Getenv("RTA_NET_TESTS") == "0" }

var errExternal = errors.New("测试模式只允许连接本机地址")

// Transport preserves the client's redirect policy and checks every network request it admits.
func Transport(base *http.Transport) http.RoundTripper {
	if !Enabled() {
		if base == nil {
			return nil
		}
		return base
	}
	if base == nil {
		base = http.DefaultTransport.(*http.Transport)
	}
	local := base.Clone()
	local.Proxy = nil
	local.DialTLS = nil
	local.DialTLSContext = nil
	local.DialContext = dial
	return localTransport{local}
}

type localTransport struct{ base *http.Transport }

func (t localTransport) RoundTrip(req *http.Request) (*http.Response, error) {
	if !hostAllowed(req.URL.Hostname()) {
		if req.Body != nil {
			req.Body.Close()
		}
		return nil, errExternal
	}
	return t.base.RoundTrip(req)
}

func hostAllowed(host string) bool {
	if strings.EqualFold(host, "localhost") {
		return true
	}
	ip, err := netip.ParseAddr(host)
	return err == nil && ip.Unmap().IsLoopback()
}

func dial(ctx context.Context, network, address string) (net.Conn, error) {
	host, port, err := net.SplitHostPort(address)
	if err != nil || !hostAllowed(host) {
		return nil, errExternal
	}
	dialer := net.Dialer{Timeout: 30 * time.Second, KeepAlive: 30 * time.Second}
	if !strings.EqualFold(host, "localhost") {
		return dialer.DialContext(ctx, network, address)
	}
	// Resolve localhost ourselves so an edited hosts file cannot send fixture traffic off machine.
	conn, err := dialer.DialContext(ctx, network, net.JoinHostPort("127.0.0.1", port))
	if err == nil || ctx.Err() != nil {
		return conn, err
	}
	return dialer.DialContext(ctx, network, net.JoinHostPort("::1", port))
}
