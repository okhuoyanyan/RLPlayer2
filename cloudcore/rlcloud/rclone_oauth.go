package main

/*
#include <stdlib.h>
*/
import "C"

import (
	"context"
	"crypto/subtle"
	"encoding/json"
	"errors"
	"io"
	"net"
	"net/http"
	"net/url"
	"os"
	"sync"
	"time"

	rc "github.com/rclone/rclone/fs"
	"github.com/rclone/rclone/lib/oauthutil"
	"golang.org/x/oauth2"
)

const rcloneOAuthLifetime = 5 * time.Minute

type rcloneOAuthSession struct {
	cancel   context.CancelFunc
	status   string
	addition map[string]string
}

var rcloneOAuth = struct {
	sync.Mutex
	sessions map[string]*rcloneOAuthSession
}{sessions: make(map[string]*rcloneOAuthSession)}

func rcloneOAuthConfig(ctx context.Context, provider string) (*oauthutil.Options, *rcloneSettings, error) {
	// Upstream Drive's configuration flow writes its scopes in a shared object.
	// Serialize that configuration call and take a private copy before release.
	var backend string
	switch provider {
	case "google":
		backend = "drive"
		rcloneGoogleConfigMu.Lock()
		defer rcloneGoogleConfigMu.Unlock()
	case "onedrive":
		backend = "onedrive"
	default:
		return nil, nil, errors.New("不支持的 rclone 服务")
	}
	info, settings, err := rcloneOptions(backend)
	if err != nil {
		return nil, nil, err
	}
	out, err := info.Config(ctx, "rlplayer-"+backend, settings, rc.ConfigIn{})
	if err == nil && backend == "drive" {
		out, err = info.Config(ctx, "rlplayer-"+backend, settings, rc.ConfigIn{State: "oauth"})
	}
	if err != nil || out == nil {
		return nil, nil, errors.New("无法读取 rclone 授权配置")
	}
	opt, ok := out.OAuth.(*oauthutil.Options)
	if !ok || opt.OAuth2Config == nil {
		return nil, nil, errors.New("此 rclone 后端没有可用的授权")
	}
	copyOptions := *opt
	copyConfig := *opt.OAuth2Config
	copyConfig.Scopes = append([]string(nil), copyConfig.Scopes...)
	copyOptions.OAuth2Config = &copyConfig
	return &copyOptions, settings, nil
}

func rcloneOAuthAddition(ctx context.Context, provider string, opt *oauthutil.Options, settings *rcloneSettings, token *oauth2.Token) (map[string]string, error) {
	if token == nil || token.AccessToken == "" || token.RefreshToken == "" {
		return nil, errors.New("账号没有返回可持续使用的授权")
	}
	if err := oauthutil.PutToken("rlplayer", settings, token, true); err != nil {
		return nil, err
	}
	result := make(map[string]string)
	if provider == "onedrive" {
		client, _, err := oauthutil.NewClient(ctx, "rlplayer", settings, opt.OAuth2Config)
		if err != nil {
			return nil, err
		}
		req, err := http.NewRequestWithContext(ctx, http.MethodGet, "https://graph.microsoft.com/v1.0/me/drive?$select=id,driveType", nil)
		if err != nil {
			return nil, err
		}
		resp, err := client.Do(req)
		if err != nil {
			return nil, err
		}
		defer resp.Body.Close()
		var drive struct {
			ID   string `json:"id"`
			Type string `json:"driveType"`
		}
		if resp.StatusCode != http.StatusOK || json.NewDecoder(io.LimitReader(resp.Body, 32768)).Decode(&drive) != nil ||
			drive.ID == "" || (drive.Type != "personal" && drive.Type != "business") {
			return nil, errors.New("未找到已授权账户的 OneDrive")
		}
		result["drive_id"], result["drive_type"] = drive.ID, drive.Type
	}
	result["token"], _ = settings.Get("token")
	return result, nil
}

func rcloneOAuthEndpoints(provider string, conf *oauth2.Config) (*url.URL, error) {
	auth, err := url.Parse(conf.Endpoint.AuthURL)
	if err != nil || auth.Scheme != "https" || auth.User != nil ||
		(provider == "google" && auth.Host != "accounts.google.com") ||
		(provider == "onedrive" && auth.Host != "login.microsoftonline.com") {
		return nil, errors.New("rclone OAuth 登录地址无效")
	}
	redirect, err := url.Parse(conf.RedirectURL)
	if err != nil || redirect.Scheme != "http" || redirect.User != nil ||
		(redirect.Hostname() != "localhost" && redirect.Hostname() != "127.0.0.1") ||
		redirect.Port() == "" || redirect.Path != "/" || redirect.RawQuery != "" {
		return nil, errors.New("rclone OAuth 回调地址无效")
	}
	return redirect, nil
}

func startRcloneOAuth(provider string) (map[string]any, error) {
	ctx, cancel := context.WithTimeout(context.Background(), rcloneOAuthLifetime)
	opt, settings, err := rcloneOAuthConfig(ctx, provider)
	if err != nil {
		cancel()
		return nil, err
	}
	conf := opt.OAuth2Config.MakeOauth2Config()
	redirect, err := rcloneOAuthEndpoints(provider, conf)
	if err != nil {
		cancel()
		return nil, err
	}
	listener, err := net.Listen("tcp4", net.JoinHostPort("127.0.0.1", redirect.Port()))
	if err != nil {
		cancel()
		return nil, errors.New("rclone 授权回调端口被占用，请结束其他授权后重试")
	}
	id, state, verifier := oauth2.GenerateVerifier(), oauth2.GenerateVerifier(), oauth2.GenerateVerifier()
	options := append([]oauth2.AuthCodeOption(nil), opt.OAuth2Opts...)
	if !opt.NoOffline {
		options = append(options, oauth2.AccessTypeOffline)
	}
	options = append(options, oauth2.S256ChallengeOption(verifier))
	session := &rcloneOAuthSession{cancel: cancel, status: "pending"}
	rcloneOAuth.Lock()
	rcloneOAuth.sessions[id] = session
	rcloneOAuth.Unlock()
	var callback sync.Once
	srv := &http.Server{ReadHeaderTimeout: 5 * time.Second, WriteTimeout: 30 * time.Second}
	srv.Handler = http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Cache-Control", "no-store")
		w.Header().Set("Content-Type", "text/plain; charset=utf-8")
		w.Header().Set("Referrer-Policy", "no-referrer")
		q := r.URL.Query()
		if r.Method != http.MethodGet || r.URL.Path != "/" || r.Host != redirect.Host ||
			subtle.ConstantTimeCompare([]byte(q.Get("state")), []byte(state)) != 1 {
			http.Error(w, "无效的网盘授权回调", http.StatusBadRequest)
			return
		}
		accepted := false
		callback.Do(func() {
			accepted = true
			exchange, stop := context.WithTimeout(ctx, 20*time.Second)
			defer stop()
			var addition map[string]string
			if q.Get("error") == "" && q.Get("code") != "" {
				token, err := conf.Exchange(exchange, q.Get("code"), oauth2.VerifierOption(verifier))
				if err == nil {
					addition, _ = rcloneOAuthAddition(exchange, provider, opt, settings, token)
				}
			}
			rcloneOAuth.Lock()
			defer rcloneOAuth.Unlock()
			if addition == nil || ctx.Err() != nil {
				session.status = "error"
				http.Error(w, "未获得只读授权，请返回 RLPlayer 查看。", http.StatusForbidden)
				return
			}
			session.status, session.addition = "ready", addition
			io.WriteString(w, "已获得只读授权。请返回 RLPlayer 完成连接。")
		})
		if !accepted {
			http.Error(w, "授权回调已处理", http.StatusGone)
		}
	})
	go func() { _ = srv.Serve(listener) }()
	go func() {
		<-ctx.Done()
		_ = srv.Close()
		rcloneOAuth.Lock()
		delete(rcloneOAuth.sessions, id)
		rcloneOAuth.Unlock()
	}()
	result := map[string]any{"ok": true, "authId": id, "authorizeUrl": conf.AuthCodeURL(state, options...)}
	if provider == "google" {
		result["warning"] = "Google 正在停用 rclone 共享客户端。若授权被拒绝，请使用自有应用授权或官方同步。"
	}
	return result, nil
}

//export rlcloud_oauth_start
func rlcloud_oauth_start(provider, opts *C.char) *C.char {
	if os.Getenv("RTA_NET_TESTS") == "0" {
		return jsonError("测试模式不启动官方授权")
	}
	var config struct {
		Consent bool `json:"consent"`
	}
	if opts == nil || json.Unmarshal([]byte(C.GoString(opts)), &config) != nil || !config.Consent {
		return jsonError("需要先确认使用 rclone 进行只读授权")
	}
	result, err := startRcloneOAuth(C.GoString(provider))
	if err != nil {
		return jsonError("%s", err.Error())
	}
	return jsonValue(result)
}

//export rlcloud_oauth_poll
func rlcloud_oauth_poll(id *C.char) *C.char {
	key := C.GoString(id)
	rcloneOAuth.Lock()
	defer rcloneOAuth.Unlock()
	session := rcloneOAuth.sessions[key]
	if session == nil {
		return jsonValue(map[string]any{"ok": true, "status": "error", "error": "授权已取消或过期，请重试"})
	}
	result := map[string]any{"ok": true, "status": session.status}
	if session.status != "pending" {
		delete(rcloneOAuth.sessions, key)
		session.cancel()
		if session.addition != nil {
			result["addition"] = session.addition
		} else {
			result["error"] = "官方未授予只读访问。可重试，或改用自有应用授权与官方同步。"
		}
	}
	return jsonValue(result)
}

//export rlcloud_oauth_cancel
func rlcloud_oauth_cancel(id *C.char) *C.char {
	key := C.GoString(id)
	rcloneOAuth.Lock()
	defer rcloneOAuth.Unlock()
	if session := rcloneOAuth.sessions[key]; session != nil {
		delete(rcloneOAuth.sessions, key)
		session.cancel()
	}
	return jsonValue(map[string]any{"ok": true})
}
