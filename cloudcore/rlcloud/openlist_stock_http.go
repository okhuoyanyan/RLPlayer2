// SPDX-License-Identifier: GPL-3.0-or-later
package main

import (
	"context"
	"errors"
	"net"
	"net/http"
	"net/url"
	"strconv"
)

type stockRuntime struct {
	URL           string `json:"url"`
	AdminPassword string `json:"admin_password"`
	PID           uint32 `json:"pid"`
}

func stockOrigin(runtime stockRuntime) (string, error) {
	u, err := url.Parse(runtime.URL)
	if err != nil || runtime.PID == 0 || len(runtime.AdminPassword) < 16 ||
		u.Scheme != "http" || u.Hostname() != "127.0.0.1" || u.User != nil || u.Path != "" ||
		u.RawQuery != "" || u.Fragment != "" || u.ForceQuery {
		return "", errors.New("invalid private OpenList runtime")
	}
	port, err := strconv.ParseUint(u.Port(), 10, 16)
	if err != nil || port == 0 || u.Host != "127.0.0.1:"+strconv.FormatUint(port, 10) {
		return "", errors.New("invalid private OpenList port")
	}
	return u.Host, nil
}

func stockHTTP(runtime stockRuntime) (*http.Client, error) {
	address, err := stockOrigin(runtime)
	if err != nil {
		return nil, err
	}
	if !stockChecksAvailable {
		return nil, errors.New("private OpenList runtime is unavailable on this platform")
	}
	transport := &http.Transport{DisableKeepAlives: true,
		DialContext: func(ctx context.Context, network, target string) (net.Conn, error) {
			if target != address {
				return nil, errors.New("private OpenList destination rejected")
			}
			conn, err := (&net.Dialer{}).DialContext(ctx, network, target)
			if err != nil {
				return nil, errors.New("private OpenList connection failed")
			}
			if !stockConnectionOwned(ctx, conn, runtime.PID) {
				conn.Close()
				return nil, errors.New("private OpenList process ownership check failed")
			}
			return conn, nil
		}}
	return &http.Client{Transport: transport, CheckRedirect: func(*http.Request, []*http.Request) error {
		return http.ErrUseLastResponse
	}}, nil
}
