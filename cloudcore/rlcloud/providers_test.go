package main

import (
	"context"
	"encoding/json"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"reflect"
	"strings"
	"sync"
	"testing"
	"time"
	"unsafe"

	"github.com/OpenListTeam/OpenList/v4/drivers/base"
	"github.com/OpenListTeam/OpenList/v4/internal/model"
	anet "github.com/OpenListTeam/OpenList/v4/internal/net"
	"github.com/OpenListTeam/OpenList/v4/internal/op"
)

type transportFunc func(*http.Request) (*http.Response, error)

func (f transportFunc) RoundTrip(req *http.Request) (*http.Response, error) { return f(req) }

type fixtureReply struct {
	body  string
	check func(*http.Request) bool
}

const mediaURL = "https://files.invalid/track.wav"
const mediaBytes = "WAVE"

func jsonReply(body string) fixtureReply { return fixtureReply{body: body} }

func withProviderTransport(t *testing.T, routes map[string]fixtureReply, rejectAuth bool) {
	t.Helper()
	confOnce.Do(func() { ensureConf(t.TempDir()) })
	transport := transportFunc(func(req *http.Request) (*http.Response, error) {
		headers := make(http.Header)
		headers.Set("Content-Type", "application/json")
		status := http.StatusOK
		key := req.Method + " " + req.URL.Host + req.URL.Path
		if req.URL.String() == mediaURL || (req.URL.Host == "www.googleapis.com" && req.URL.Query().Get("alt") == "media") || req.URL.Host == "d.pcs.baidu.com" {
			if req.URL.Host == "www.googleapis.com" && req.Header.Get("Authorization") != "Bearer fresh" {
				t.Error("Google media omitted access token")
			}
			if req.URL.Host == "d.pcs.baidu.com" && req.URL.Query().Get("access_token") != "fresh" {
				t.Error("Baidu media omitted access token")
			}
			body := mediaBytes
			switch req.Header.Get("Range") {
			case "":
			case "bytes=0-0":
				body = mediaBytes[:1]
				status = 206
				headers.Set("Content-Range", "bytes 0-0/4")
			case "bytes=1-2":
				body = mediaBytes[1:3]
				status = 206
				headers.Set("Content-Range", "bytes 1-2/4")
			case "bytes=0-3":
				status = 206
				headers.Set("Content-Range", "bytes 0-3/4")
			default:
				return nil, fmt.Errorf("unexpected media Range %q", req.Header.Get("Range"))
			}
			return &http.Response{StatusCode: status, Header: headers, ContentLength: int64(len(body)), Body: io.NopCloser(strings.NewReader(body)), Request: req}, nil
		}
		reply, ok := routes[key]
		if !ok {
			t.Errorf("unexpected production endpoint %s", key)
			return nil, fmt.Errorf("unexpected provider request")
		}
		if reply.check != nil && !reply.check(req) {
			t.Errorf("unexpected credentials, scope, or object ID at %s", key)
		}
		if rejectAuth {
			status = 401
			reply.body = `{"error":"invalid_grant","error_description":"fixture refused","code":401,"state":false}`
		}
		if strings.HasPrefix(reply.body, "<") {
			headers.Set("Content-Type", "application/xml")
		}
		return &http.Response{StatusCode: status, Header: headers, ContentLength: int64(len(reply.body)), Body: io.NopCloser(strings.NewReader(reply.body)), Request: req}, nil
	})
	installProviderTransport(t, transport)
}

func installProviderTransport(t *testing.T, transport http.RoundTripper) {
	t.Helper()
	confOnce.Do(func() { ensureConf(t.TempDir()) })
	for _, client := range []*http.Client{base.RestyClient.GetClient(), base.NoRedirectClient.GetClient(), anet.HttpClient(), cloudHTTP} {
		old := client.Transport
		client.Transport = transport
		t.Cleanup(func() { client.Transport = old })
	}
}

func TestOfficialProviders(t *testing.T) {
	const credentials = `"client_id":"fixture-app","client_secret":"fixture-secret","refresh_token":"old"`
	const rotate = `{"access_token":"fresh","refresh_token":"rotated"}`
	const grant = `"auth_source":"openlist","refresh_token":"old"`
	const msFile = `{"id":"42","name":"track.wav","size":4,"file":{},"@microsoft.graph.downloadUrl":"` + mediaURL + `"}`
	rows := []struct {
		name, addition, root string
		routes               map[string]fixtureReply
		rotated              map[string]string
		cacheOnly            bool
	}{
		{"BaiduNetdisk", credentials, "/", map[string]fixtureReply{
			"GET openapi.baidu.com/oauth/2.0/token":      {rotate, func(req *http.Request) bool { return req.URL.Query().Get("client_id") == "fixture-app" }},
			"GET pan.baidu.com/rest/2.0/xpan/nas":        jsonReply(`{"errno":0,"vip_type":0}`),
			"GET pan.baidu.com/rest/2.0/xpan/file":       {`{"errno":0,"list":[{"fs_id":42,"server_filename":"track.wav","path":"/track.wav","size":4}]}`, func(req *http.Request) bool { return req.URL.Query().Get("dir") == "/" }},
			"GET pan.baidu.com/rest/2.0/xpan/multimedia": {`{"errno":0,"list":[{"dlink":"https://d.pcs.baidu.com/file/42?sign=fixture"}]}`, func(req *http.Request) bool { return req.URL.Query().Get("fsids") == "[42]" }},
		}, map[string]string{"refresh_token": "rotated"}, false},
		{"QuarkOpen", `"app_id":"fixture-app","sign_key":"fixture-secret","access_token":"fresh"`, "0", map[string]fixtureReply{
			"GET open-api-drive.quark.cn/open/v1/user/info": {`{"data":{"user_id":"fixture"}}`, func(req *http.Request) bool {
				return req.Header.Get("x-pan-client-id") == "fixture-app" && req.Header.Get("x-pan-token") != "" && req.URL.Query().Get("access_token") == "fresh"
			}},
			"POST open-api-drive.quark.cn/open/v1/file/list":             jsonReply(`{"data":{"last_page":true,"file_list":[{"fid":"42","filename":"track.wav","file_type":"1","size":4}]}}`),
			"POST open-api-drive.quark.cn/open/v1/file/get_download_url": jsonReply(`{"data":{"download_url":"` + mediaURL + `"}}`),
		}, nil, false},
		{"AliyundriveOpen", `"client_id":"fixture-app","client_secret":"fixture-secret","refresh_token":"x.eyJzdWIiOiJmaXh0dXJlIn0.old"`, "root", map[string]fixtureReply{
			"POST openapi.alipan.com/oauth/access_token":                  jsonReply(`{"access_token":"fresh","refresh_token":"x.eyJzdWIiOiJmaXh0dXJlIn0.rotated"}`),
			"POST openapi.alipan.com/adrive/v1.0/user/getDriveInfo":       {`{"user_id":"fixture","resource_drive_id":"resource"}`, func(req *http.Request) bool { return req.Header.Get("Authorization") == "Bearer fresh" }},
			"POST openapi.alipan.com/adrive/v1.0/openFile/list":           jsonReply(`{"items":[{"file_id":"42","name":"track.wav","type":"file","size":4}]}`),
			"POST openapi.alipan.com/adrive/v1.0/openFile/getDownloadUrl": jsonReply(`{"url":"` + mediaURL + `"}`),
		}, map[string]string{"refresh_token": "x.eyJzdWIiOiJmaXh0dXJlIn0.rotated"}, true},
		{"115 Open", `"refresh_token":"old"`, "0", map[string]fixtureReply{
			"POST passportapi.115.com/open/refreshToken": jsonReply(`{"code":0,"data":` + rotate + `}`),
			"GET proapi.115.com/open/user/info":          {`{"state":true,"data":{}}`, func(req *http.Request) bool { return req.Header.Get("Authorization") == "Bearer fresh" }},
			"GET proapi.115.com/open/ufile/files":        {`{"state":true,"count":1,"data":[{"fid":"42","fn":"track.wav","fc":"1","pc":"pick","fs":4}]}`, func(req *http.Request) bool { return req.URL.Query().Get("cid") == "0" }},
			"POST proapi.115.com/open/ufile/downurl":     jsonReply(`{"state":true,"data":{"42":{"url":{"url":"` + mediaURL + `"}}}}`),
		}, map[string]string{"access_token": "fresh", "refresh_token": "rotated"}, false},
		{"123 Open", `"ClientID":"fixture-app","ClientSecret":"fixture-secret"`, "0", map[string]fixtureReply{
			"POST open-api.123pan.com/api/v1/access_token": jsonReply(`{"code":0,"data":{"accessToken":"fresh","expiredAt":"2099-01-01T00:00:00Z"}}`),
			"GET open-api.123pan.com/api/v2/file/list": {`{"code":0,"data":{"lastFileId":-1,"fileList":[{"fileId":42,"filename":"track.wav","size":4,"type":0}]}}`, func(req *http.Request) bool {
				return req.Header.Get("Authorization") == "Bearer fresh" && req.URL.Query().Get("parentFileId") == "0"
			}},
			"GET open-api.123pan.com/api/v1/file/download_info": jsonReply(`{"code":0,"data":{"downloadUrl":"` + mediaURL + `"}}`),
		}, nil, false},
		{"Onedrive", `"client_id":"fixture-app","refresh_token":"old","tenant":"consumers"`, "/", map[string]fixtureReply{
			"POST login.microsoftonline.com/consumers/oauth2/v2.0/token": {rotate, func(req *http.Request) bool {
				return req.ParseForm() == nil && req.PostForm.Get("client_id") == "fixture-app" && !req.PostForm.Has("redirect_uri") && !req.PostForm.Has("client_secret")
			}},
			"GET graph.microsoft.com/v1.0/me/drive/root/children":    {`{"value":[` + msFile + `]}`, func(req *http.Request) bool { return req.Header.Get("Authorization") == "Bearer fresh" }},
			"GET graph.microsoft.com/v1.0/me/drive/root:/track.wav:": jsonReply(msFile),
		}, map[string]string{"refresh_token": "rotated"}, false},
		{"GoogleDrive", credentials, "root", map[string]fixtureReply{
			"POST www.googleapis.com/oauth2/v4/token": jsonReply(rotate),
			"GET www.googleapis.com/drive/v3/files": {`{"files":[{"id":"42","name":"track.wav","size":"4","mimeType":"audio/wav"}]}`, func(req *http.Request) bool {
				return req.Header.Get("Authorization") == "Bearer fresh" && strings.Contains(req.URL.Query().Get("q"), "'root'")
			}},
			"GET www.googleapis.com/drive/v3/files/42": jsonReply(`{"id":"42"}`),
		}, map[string]string{"refresh_token": "rotated"}, false},
		{"123 Open", grant, "0", map[string]fixtureReply{
			"GET api.oplist.org/123cloud/renewapi": {`{"access_token":"fresh","refresh_token":"rotated","expires_in":"3600"}`, brokerGrantQuery("123cloud_oa")},
			"GET open-api.123pan.com/api/v2/file/list": {`{"code":0,"data":{"lastFileId":-1,"fileList":[{"fileId":42,"filename":"track.wav","size":4,"type":0}]}}`, func(req *http.Request) bool {
				return req.Header.Get("Authorization") == "Bearer fresh" && req.URL.Query().Get("parentFileId") == "0"
			}},
			"GET open-api.123pan.com/api/v1/file/download_info": jsonReply(`{"code":0,"data":{"downloadUrl":"` + mediaURL + `"}}`),
		}, map[string]string{"refresh_token": "rotated"}, false},
		{"Onedrive", grant + `,"region":"global"`, "/", map[string]fixtureReply{
			"GET api.oplist.org/onedrive/renewapi": {rotate, brokerGrantQuery("onedrive_pr")},
			"GET graph.microsoft.com/v1.0/me/drive/root/children": {`{"value":[` + msFile + `]}`, func(req *http.Request) bool {
				return req.Header.Get("Authorization") == "Bearer fresh"
			}},
			"GET graph.microsoft.com/v1.0/me/drive/root:/track.wav:": jsonReply(msFile),
		}, map[string]string{"refresh_token": "rotated"}, false},
		{"GoogleDrive", grant, "root", map[string]fixtureReply{
			"GET api.oplist.org/googleui/renewapi": {`{"access_token":"fresh","refresh_token":"old"}`, brokerGrantQuery("googleui_go")},
			"GET www.googleapis.com/drive/v3/files": {`{"files":[{"id":"42","name":"track.wav","size":"4","mimeType":"audio/wav"}]}`, func(req *http.Request) bool {
				return req.Header.Get("Authorization") == "Bearer fresh" && strings.Contains(req.URL.Query().Get("q"), "'root'")
			}},
			"GET www.googleapis.com/drive/v3/files/42": jsonReply(`{"id":"42"}`),
		}, nil, false},
		{"189CloudOpen", `"app_secret":"fixture-secret","access_token":"fresh"`, "", map[string]fixtureReply{
			"GET api.cloud.189.cn/listFiles.action": {`<listFiles><lastRev>1</lastRev><fileList><count>1</count><file><id>42</id><name>track.wav</name><size>4</size></file></fileList></listFiles>`, func(req *http.Request) bool {
				return req.Header.Get("AccessToken") == "fresh" && req.Header.Get("Signature") == telecomSignature("fixture-secret", "fresh", req.URL.Path, req.Header.Get("Date")) && req.URL.Query().Get("folderId") == "" && req.URL.Query().Get("pageNum") == "1"
			}},
			"GET api.cloud.189.cn/getFileDownloadUrl.action": {`<fileDownloadUrl>` + mediaURL + `</fileDownloadUrl>`, func(req *http.Request) bool { return req.URL.Query().Get("fileId") == "42" }},
		}, nil, false},
	}
	for _, tc := range rows {
		t.Run(tc.name, func(t *testing.T) {
			withProviderTransport(t, tc.routes, false)
			ctx := t.Context()
			cfg := initConfig{Driver: tc.name, MountID: "fixture-mount", Addition: json.RawMessage(`{` + tc.addition + `,"use_online_api":true,"api_url_address":"https://unapproved.invalid/","download_api":"crack"}`)}
			if _, result := openStorage(initConfig{Driver: tc.name, Addition: json.RawMessage(`{}`)}); result != -5 {
				t.Fatalf("missing credential result: %d", result)
			}
			h, code := openStorage(cfg)
			if code != 0 {
				t.Fatalf("official mount result: %d", code)
			}
			defer h.release()
			if h.root != tc.root {
				t.Fatalf("root is %q, expected %q", h.root, tc.root)
			}
			root, err := h.rootObject(ctx)
			if err != nil {
				t.Fatal(err)
			}
			items, err := h.drv.List(ctx, root, model.ListArgs{})
			if err != nil || len(items) != 1 || items[0].GetID() != "42" {
				t.Fatalf("list result: %d, %v", len(items), err)
			}
			link, size, err := h.fileLink(ctx, "track.wav")
			if err != nil || size != 4 {
				t.Fatalf("link result: size=%d %v", size, err)
			}
			defer link.Close()
			ok, err := h.supportsRange(ctx, "track.wav")
			if err != nil || ok == tc.cacheOnly {
				t.Fatalf("range preflight: %t %v", ok, err)
			}
			r := rangeFile{link: link, size: size}
			var raw [4]byte
			if err := r.read(ctx, 0, raw[:]); err != nil || string(raw[:]) != mediaBytes {
				t.Fatalf("read result: %q %v", raw, err)
			}
			if !tc.cacheOnly {
				if err := r.read(ctx, 1, raw[:2]); err != nil || string(raw[:2]) != "AV" {
					t.Fatalf("seek result: %q %v", raw[:2], err)
				}
			}
			changed, err := h.rotatedTokens()
			if err != nil || (len(tc.rotated) > 0 && !reflect.DeepEqual(changed, tc.rotated)) || len(changed) != len(tc.rotated) {
				t.Fatalf("rotation fields or values differ, err=%v", err)
			}
			t.Logf("root=%q; listed ID=42; official link and four content bytes verified; ranged seek=%t; rotation fields=%d", h.root, !tc.cacheOnly, len(changed))
			t.Run("invalid-grant", func(t *testing.T) {
				withProviderTransport(t, tc.routes, true)
				rejected, code := openStorage(cfg)
				if code != 0 {
					if code != -6 && code != openListReauthInitStatus {
						t.Fatalf("invalid authorization returned %d", code)
					}
					return
				}
				defer rejected.release()
				root, err := rejected.rootObject(t.Context())
				if err == nil {
					_, err = rejected.drv.List(t.Context(), root, model.ListArgs{})
				}
				if err == nil {
					t.Fatal("invalid authorization allowed browsing")
				}
			})
		})
	}
}

func TestQuarkDrivers(t *testing.T) {
	t.Run("QuarkTV", func(t *testing.T) {
		installProviderTransport(t, transportFunc(func(req *http.Request) (*http.Response, error) {
			headers := make(http.Header)
			headers.Set("Content-Type", "application/json")
			if req.URL.String() == mediaURL {
				status := http.StatusOK
				body := mediaBytes
				if req.Header.Get("Range") == "bytes=0-3" {
					status = http.StatusPartialContent
					headers.Set("Content-Range", "bytes 0-3/4")
				}
				return &http.Response{StatusCode: status, Header: headers, ContentLength: int64(len(body)), Body: io.NopCloser(strings.NewReader(body)), Request: req}, nil
			}
			var body string
			switch req.URL.Host + req.URL.Path {
			case "api.extscreen.com/quarkdrive/token":
				body = `{"code":200,"message":"ok","data":{"access_token":"qtv-acc","refresh_token":"qtv-rotated"}}`
			case "open-api-drive.quark.cn/user":
				if req.Header.Get("x-pan-token") == "" || req.URL.Query().Get("access_token") != "qtv-acc" {
					t.Errorf("QuarkTV /user missing signed headers or access_token")
				}
				body = `{"status":0,"errno":0}`
			case "open-api-drive.quark.cn/file":
				if req.URL.Query().Get("method") == "list" {
					if req.URL.Query().Get("page_index") == "0" {
						body = `{"status":0,"errno":0,"data":{"total_count":1,"files":[{"fid":"42","filename":"track.wav","size":4,"isdir":0}]}}`
					} else {
						body = `{"status":0,"errno":0,"data":{"total_count":1,"files":[]}}`
					}
				} else if req.URL.Query().Get("method") == "download" {
					body = `{"status":0,"errno":0,"data":{"download_url":"` + mediaURL + `"}}`
				} else {
					return nil, fmt.Errorf("unexpected QuarkTV /file method %q", req.URL.Query().Get("method"))
				}
			default:
				return nil, fmt.Errorf("unexpected QuarkTV request %s", req.URL.String())
			}
			return &http.Response{StatusCode: http.StatusOK, Header: headers, ContentLength: int64(len(body)), Body: io.NopCloser(strings.NewReader(body)), Request: req}, nil
		}))
		h, code := openStorage(initConfig{Driver: "QuarkTV", MountID: "qtv", Addition: json.RawMessage(`{"refresh_token":"qtv-old","device_id":"0123456789abcdef0123456789abcdef"}`)})
		if code != 0 {
			t.Fatalf("QuarkTV mount failed: %d", code)
		}
		defer h.release()
		root, err := h.rootObject(t.Context())
		if err != nil {
			t.Fatal(err)
		}
		items, err := h.drv.List(t.Context(), root, model.ListArgs{})
		if err != nil || len(items) != 1 || items[0].GetID() != "42" {
			t.Fatalf("QuarkTV list: %d %v", len(items), err)
		}
		link, size, err := h.fileLink(t.Context(), "track.wav")
		if err != nil || size != 4 {
			t.Fatalf("QuarkTV link: size=%d %v", size, err)
		}
		link.Close()
		changed, err := h.rotatedTokens()
		if err != nil || changed["refresh_token"] != "qtv-rotated" {
			t.Fatalf("QuarkTV rotation mismatch: %#v %v", changed, err)
		}
	})

	t.Run("Quark", func(t *testing.T) {
		installProviderTransport(t, transportFunc(func(req *http.Request) (*http.Response, error) {
			headers := make(http.Header)
			headers.Set("Content-Type", "application/json")
			if req.URL.String() == mediaURL {
				if req.Header.Get("Cookie") == "" {
					t.Error("Quark download omitted Cookie header")
				}
				return &http.Response{StatusCode: http.StatusOK, Header: headers, ContentLength: 4, Body: io.NopCloser(strings.NewReader(mediaBytes)), Request: req}, nil
			}
			var body string
			switch req.URL.Host + req.URL.Path {
			case "drive.quark.cn/1/clouddrive/config":
				headers.Add("Set-Cookie", "__puus=rotated; Path=/")
				body = `{"status":200,"code":0,"message":"ok","data":{}}`
			case "drive.quark.cn/1/clouddrive/file/sort":
				body = `{"status":200,"code":0,"metadata":{"total":1},"data":{"list":[{"fid":"42","file_name":"track.wav","size":4,"file":true}]}}`
			case "drive.quark.cn/1/clouddrive/file/download":
				body = `{"status":200,"code":0,"data":[{"fid":"42","download_url":"` + mediaURL + `"}]}`
			default:
				return nil, fmt.Errorf("unexpected Quark request %s", req.URL.String())
			}
			return &http.Response{StatusCode: http.StatusOK, Header: headers, ContentLength: int64(len(body)), Body: io.NopCloser(strings.NewReader(body)), Request: req}, nil
		}))
		h, code := openStorage(initConfig{Driver: "Quark", MountID: "qk", Addition: json.RawMessage(`{"cookie":"__pus=a; __puus=old"}`)})
		if code != 0 {
			t.Fatalf("Quark mount failed: %d", code)
		}
		defer h.release()
		root, err := h.rootObject(t.Context())
		if err != nil {
			t.Fatal(err)
		}
		items, err := h.drv.List(t.Context(), root, model.ListArgs{})
		if err != nil || len(items) != 1 || items[0].GetID() != "42" {
			t.Fatalf("Quark list: %d %v", len(items), err)
		}
		link, size, err := h.fileLink(t.Context(), "track.wav")
		if err != nil || size != 4 || link.Header.Get("Cookie") == "" {
			t.Fatalf("Quark link: size=%d cookie=%q %v", size, link.Header.Get("Cookie"), err)
		}
		link.Close()
		changed, err := h.rotatedTokens()
		if err != nil || changed["cookie"] != "__pus=a;__puus=rotated" {
			t.Fatalf("Quark cookie rotation mismatch: %#v %v", changed, err)
		}
	})
}

func brokerGrantQuery(driver string) func(*http.Request) bool {
	return func(req *http.Request) bool {
		q := req.URL.Query()
		return req.URL.Scheme == "https" && len(q) == 3 && q.Get("refresh_ui") == "old" &&
			q.Get("driver_txt") == driver && q.Get("server_use") == "true" && req.Header.Get("Authorization") == ""
	}
}

func TestNewOpenListGrantRejectsUnapprovedIssuers(t *testing.T) {
	for driver, route := range map[string]string{
		"123 Open": "/123cloud/renewapi", "GoogleDrive": "/googleui/renewapi", "Onedrive": "/onedrive/renewapi",
	} {
		cfg := initConfig{Driver: driver, MountID: "fixture-grant",
			Addition: json.RawMessage(`{"auth_source":"openlist","refresh_token":"old","api_url_address":"https://unapproved.invalid/"}`)}
		t.Run(driver, func(t *testing.T) { assertOpenListGrantRejectsRedirect(t, cfg, "api.oplist.org", route) })
	}
	withProviderTransport(t, nil, false)
	for driver, field := range map[string]string{
		"Onedrive": `,"region":"cn"`, "QuarkOpen": "", "AliyundriveOpen": "", "189CloudOpen": "", "139CloudOpen": "",
	} {
		cfg := initConfig{Driver: driver, MountID: "fixture-grant",
			Addition: json.RawMessage(`{"auth_source":"openlist","refresh_token":"old"` + field + `}`)}
		if _, code := openStorage(cfg); code != -5 {
			t.Fatalf("unapproved OpenList driver or region %s returned %d", driver, code)
		}
	}
}

func TestOpenListOneDriveRejectsUnapprovedPagination(t *testing.T) {
	withProviderTransport(t, map[string]fixtureReply{
		"GET api.oplist.org/onedrive/renewapi":                {`{"access_token":"fresh","refresh_token":"rotated"}`, brokerGrantQuery("onedrive_pr")},
		"GET graph.microsoft.com/v1.0/me/drive/root/children": jsonReply(`{"value":[],"@odata.nextLink":"https://unapproved.invalid/collect"}`),
	}, false)
	cfg := initConfig{Driver: "Onedrive", MountID: "fixture-grant",
		Addition: json.RawMessage(`{"auth_source":"openlist","refresh_token":"old"}`)}
	h, code := openStorage(cfg)
	if code != 0 {
		t.Fatalf("shared OneDrive mount returned %d", code)
	}
	defer h.release()
	root, err := h.rootObject(t.Context())
	if err != nil {
		t.Fatal(err)
	}
	if _, err := h.drv.List(t.Context(), root, model.ListArgs{}); err == nil ||
		err.Error() != "OneDrive API origin rejected" {
		t.Fatal("OneDrive followed unapproved pagination link")
	}
}

func TestOpenList123MissingExpiry(t *testing.T) {
	withProviderTransport(t, map[string]fixtureReply{
		"GET api.oplist.org/123cloud/renewapi": {`{"access_token":"fresh","refresh_token":"rotated"}`, brokerGrantQuery("123cloud_oa")},
		"GET open-api.123pan.com/api/v2/file/list": {`{"code":0,"data":{"lastFileId":-1,"fileList":[]}}`, func(req *http.Request) bool {
			return req.Header.Get("Authorization") == "Bearer fresh"
		}},
	}, false)
	h, code := openStorage(initConfig{Driver: "123 Open", MountID: "fixture-grant",
		Addition: json.RawMessage(`{"auth_source":"openlist","refresh_token":"old"}`)})
	if code != 0 {
		t.Fatalf("shared 123 mount with provider-omitted expires_in returned %d", code)
	}
	defer h.release()
	root, err := h.rootObject(t.Context())
	if err != nil {
		t.Fatal(err)
	}
	if _, err := h.drv.List(t.Context(), root, model.ListArgs{}); err != nil {
		t.Fatal("valid token with unknown expiry was not retained")
	}
}

func providerResponse(req *http.Request, status int, typ, body string) *http.Response {
	return &http.Response{StatusCode: status, Header: http.Header{"Content-Type": {typ}}, ContentLength: int64(len(body)), Body: io.NopCloser(strings.NewReader(body)), Request: req}
}

func TestOpenListBaiduGrant(t *testing.T) {
	const addition = `{"auth_source":"openlist","refresh_token":"old","client_id":"ignored","client_secret":"ignored","api_url_address":"https://unapproved.invalid/","use_online_api":false}`
	cfg := initConfig{Driver: "BaiduNetdisk", Root: "/Music", MountID: "fixture-grant", Addition: json.RawMessage(addition)}
	for _, empty := range []bool{false, true} {
		files := `{"errno":0,"list":[{"fs_id":42,"server_filename":"track.wav","path":"/Music/track.wav","size":4}]}`
		if empty {
			files = `{"errno":0,"list":[]}`
		}
		t.Run(fmt.Sprintf("empty=%t", empty), func(t *testing.T) {
			withProviderTransport(t, map[string]fixtureReply{
				"GET api.oplist.org/baiduyun/renewapi": {`{"access_token":"fresh","refresh_token":"rotated"}`, func(req *http.Request) bool {
					q := req.URL.Query()
					return req.URL.Scheme == "https" && len(q) == 3 && q.Get("refresh_ui") == "old" &&
						q.Get("server_use") == "true" && q.Get("driver_txt") == "baiduyun_go"
				}},
				"GET pan.baidu.com/rest/2.0/xpan/nas": jsonReply(`{"errno":0,"vip_type":0}`),
				"GET pan.baidu.com/rest/2.0/xpan/file": {files, func(req *http.Request) bool {
					return req.URL.Query().Get("dir") == "/Music" && req.URL.Query().Get("access_token") == "fresh"
				}},
				"GET pan.baidu.com/rest/2.0/xpan/multimedia": jsonReply(`{"errno":0,"list":[{"dlink":"https://unapproved.invalid/"}]}`),
			}, false)
			h, code := openStorage(cfg)
			if code != 0 {
				t.Fatalf("OpenList mount failed: %d", code)
			}
			defer h.release()
			root, err := h.rootObject(t.Context())
			if err != nil {
				t.Fatal(err)
			}
			items, err := h.drv.List(t.Context(), root, model.ListArgs{})
			if err != nil || (len(items) == 0) != empty || (!empty && items[0].GetID() != "42") {
				t.Fatalf("OpenList listing failed: entries=%d, err=%v", len(items), err)
			}
			if !empty {
				if link, err := h.drv.Link(t.Context(), items[0], model.LinkArgs{}); err == nil || link != nil {
					t.Fatal("Baidu granted access token could be attached to an unapproved media origin")
				}
			}
			changed, err := h.rotatedTokens()
			if err != nil || !reflect.DeepEqual(changed, map[string]string{"access_token": "fresh", "refresh_token": "rotated"}) {
				t.Fatal("expected the usable access token and rotated refresh token in the snapshot")
			}
		})
	}
	t.Run("renew-redirect", func(t *testing.T) {
		assertOpenListGrantRejectsRedirect(t, cfg, "api.oplist.org", "/baiduyun/renewapi")
	})
	t.Run("invalid-listing", func(t *testing.T) {
		withProviderTransport(t, map[string]fixtureReply{
			"GET api.oplist.org/baiduyun/renewapi": jsonReply(`{"access_token":"fresh","refresh_token":"rotated"}`),
			"GET pan.baidu.com/rest/2.0/xpan/nas":  jsonReply(`{"errno":0,"vip_type":0}`),
			"GET pan.baidu.com/rest/2.0/xpan/file": jsonReply(`{"text":"fresh fixture-secret"}`),
		}, false)
		h, code := openStorage(cfg)
		if code != 0 {
			t.Fatalf("OpenList mount failed: %d", code)
		}
		defer h.release()
		root, err := h.rootObject(t.Context())
		if err != nil {
			t.Fatal(err)
		}
		if _, err := h.drv.List(t.Context(), root, model.ListArgs{}); err == nil ||
			strings.Contains(err.Error(), "fresh") || strings.Contains(err.Error(), "fixture-secret") {
			t.Fatal("bad or sensitive provider response was not rejected safely")
		}
	})
}

func TestOpenList115Grant(t *testing.T) {
	cfg := initConfig{Driver: "115 Open", MountID: "fixture-grant",
		Addition: json.RawMessage(`{"auth_source":"openlist","access_token":"expired","refresh_token":"old"}`)}
	t.Run("list-and-rotate", func(t *testing.T) {
		installProviderTransport(t, transportFunc(func(req *http.Request) (*http.Response, error) {
			var body string
			switch req.Method + " " + req.URL.Host + req.URL.Path {
			case "POST passportapi.115.com/open/refreshToken":
				if req.URL.Scheme != "https" || req.ParseForm() != nil || len(req.PostForm) != 1 || req.PostForm.Get("refresh_token") != "old" {
					t.Fatal("115 SDK renewal must use only the refresh token at the fixed HTTPS endpoint")
				}
				body = `{"code":0,"data":{"access_token":"fresh","refresh_token":"rotated"}}`
			case "GET proapi.115.com/open/user/info":
				switch req.Header.Get("Authorization") {
				case "Bearer expired":
					body = `{"state":false,"code":40140116}`
				case "Bearer fresh":
					body = `{"state":true,"data":{}}`
				default:
					t.Fatal("115 SDK omitted the access token")
				}
			case "GET proapi.115.com/open/ufile/files":
				if req.Header.Get("Authorization") != "Bearer fresh" || req.URL.Query().Get("cid") != "0" {
					t.Fatal("115 did not list the saved root using the refreshed session")
				}
				body = `{"state":true,"count":1,"data":[{"fid":"42","fn":"track.wav","fc":"1","pc":"pick","fs":4}]}`
			default:
				t.Fatalf("unexpected production endpoint %s%s", req.URL.Host, req.URL.Path)
			}
			return providerResponse(req, 200, "application/json", body), nil
		}))
		h, code := openStorage(cfg)
		if code != 0 {
			t.Fatalf("115 OpenList mount failed: %d", code)
		}
		defer h.release()
		root, err := h.rootObject(t.Context())
		if err != nil {
			t.Fatal(err)
		}
		items, err := h.drv.List(t.Context(), root, model.ListArgs{})
		if err != nil || len(items) != 1 || items[0].GetID() != "42" {
			t.Fatalf("115 directory list failed: entries=%d, err=%v", len(items), err)
		}
		changed, err := h.rotatedTokens()
		if err != nil || !reflect.DeepEqual(changed, map[string]string{"access_token": "fresh", "refresh_token": "rotated"}) {
			t.Fatal("expected the rotated token pair in the snapshot")
		}
	})
	t.Run("user-info-redirect", func(t *testing.T) {
		assertOpenListGrantRejectsRedirect(t, cfg, "proapi.115.com", "/open/user/info")
	})
}

func TestOpenListBaiduGrantTraversesPagedRoot(t *testing.T) {
	const folder = "古典 & 现场"
	const song = "序曲.flac"
	var firstPage []map[string]any
	for id := range 1000 {
		firstPage = append(firstPage, map[string]any{
			"fs_id": id + 1, "server_filename": fmt.Sprintf("第 %d 首.flac", id),
		})
	}
	encodeList := func(items []map[string]any) string {
		b, err := json.Marshal(map[string]any{"errno": 0, "list": items})
		if err != nil {
			t.Fatal(err)
		}
		return string(b)
	}
	var pages []string
	installProviderTransport(t, transportFunc(func(req *http.Request) (*http.Response, error) {
		var body string
		switch req.Method + " " + req.URL.Host + req.URL.Path {
		case "GET api.oplist.org/baiduyun/renewapi":
			body = `{"access_token":"fresh","refresh_token":"rotated"}`
		case "GET pan.baidu.com/rest/2.0/xpan/nas":
			body = `{"errno":0,"vip_type":0}`
		case "GET pan.baidu.com/rest/2.0/xpan/file":
			q := req.URL.Query()
			if q.Get("access_token") != "fresh" || q.Get("method") != "list" || q.Get("limit") != "1000" {
				t.Fatal("Baidu directory request did not use the authorized xpan listing")
			}
			page := q.Get("dir") + " @" + q.Get("start")
			pages = append(pages, page)
			switch page {
			case "/ @0":
				body = encodeList(firstPage)
			case "/ @1000":
				body = encodeList([]map[string]any{{"fs_id": 1001, "server_filename": folder, "path": "/" + folder, "isdir": 1}})
			case "/" + folder + " @0":
				body = encodeList([]map[string]any{{"fs_id": 1002, "server_filename": song, "path": "/" + folder + "/" + song}})
			default:
				t.Fatal("unexpected Baidu list path or page")
			}
		default:
			t.Fatal("unexpected provider endpoint during directory navigation")
		}
		return providerResponse(req, 200, "application/json", body), nil
	}))
	h, code := openStorage(initConfig{Driver: "BaiduNetdisk", MountID: "fixture-paged-grant",
		Addition: json.RawMessage(`{"auth_source":"openlist","refresh_token":"old"}`)})
	if code != 0 {
		t.Fatalf("Baidu mount status %d", code)
	}
	defer h.release()
	dir, err := h.object(t.Context(), folder)
	if err != nil || !dir.IsDir() || dir.GetID() != "1001" {
		t.Fatalf("Baidu folder beyond page one was not resolved: %v", err)
	}
	rows, err := h.drv.List(t.Context(), dir, model.ListArgs{})
	if err != nil || len(rows) != 1 || rows[0].GetName() != song ||
		!reflect.DeepEqual(pages, []string{"/ @0", "/ @1000", "/" + folder + " @0"}) {
		t.Fatalf("Baidu nested folder was not listed with the expected paths and page offsets: %v", err)
	}
}

func TestBaiduCloudScanPagesAndCancellation(t *testing.T) {
	const root = "/Music"
	const folder = root + "/Selection"
	const total = 32001
	var pages []int
	var pagesMu sync.Mutex
	entered := make(chan struct{})
	blocked := true
	installProviderTransport(t, transportFunc(func(req *http.Request) (*http.Response, error) {
		query := req.URL.Query()
		const fixtureToken = "fixture-access"
		if query.Get("access_token") != fixtureToken || req.URL.Host != "pan.baidu.com" {
			t.Error("unexpected Baidu fixture request")
		}
		if req.URL.Path == "/rest/2.0/xpan/nas" {
			return providerResponse(req, 200, "application/json", "{\"errno\":0,\"vip_type\":0}"), nil
		}
		const pageSize = 1000
		var offset int
		_, err := fmt.Sscan(query.Get("start"), &offset)
		if err != nil || query.Get("limit") != "1000" || query.Get("method") != "list" {
			t.Error("missing Baidu directory page parameters")
		}
		dir := query.Get("dir")
		if dir == folder && offset == pageSize && blocked {
			close(entered)
			<-req.Context().Done()
			return nil, req.Context().Err()
		}
		rows := make([]map[string]any, 0, pageSize)
		switch dir {
		case folder:
			pagesMu.Lock()
			pages = append(pages, offset)
			pagesMu.Unlock()
			for i := offset; i < min(offset+pageSize, total); i++ {
				name := fmt.Sprintf("fixture-%05d.flac", i)
				rows = append(rows, map[string]any{"fs_id": i + 1, "server_filename": name, "path": dir + "/" + name})
			}
		case root + "/Independent":
			rows = append(rows, map[string]any{"fs_id": 42000, "server_filename": "other.flac", "path": dir + "/other.flac"})
		default:
			t.Errorf("unexpected directory request (ancestor should not be listed): %s", dir)
		}
		body, _ := json.Marshal(map[string]any{"errno": 0, "list": rows})
		return providerResponse(req, 200, "application/json", string(body)), nil
	}))
	h, status := openStorage(initConfig{Driver: "BaiduNetdisk", Root: root, MountID: "fixture-scan",
		Addition: json.RawMessage("{\"auth_source\":\"openlist\",\"refresh_token\":\"fixture-refresh\",\"access_token\":\"fixture-access\"}")})
	if status != 0 {
		t.Fatalf("openStorage status %d", status)
	}
	defer h.release()
	pager, ok := h.drv.(interface {
		ListScanPage(context.Context, string, int) ([]model.Obj, int, int, error)
	})
	if !ok {
		t.Fatal("Baidu cloud scan driver has no paginated reader")
	}
	ctx, cancel := context.WithCancel(t.Context())
	defer cancel()
	finished := make(chan error, 1)
	go func() {
		_, _, _, err := pager.ListScanPage(ctx, folder, 1000)
		finished <- err
	}()
	select {
	case <-entered:
	case <-time.After(2 * time.Second):
		t.Fatal("the second page wasn't requested")
	}
	browse, finishBrowse := context.WithTimeout(t.Context(), time.Second)
	defer finishBrowse()
	independent, next, _, err := pager.ListScanPage(browse, root+"/Independent", 0)
	if err != nil || next != 0 || len(independent) != 1 || independent[0].GetName() != "other.flac" {
		t.Fatalf("independent folder did not load, tracking %d results with %v", len(independent), err)
	}
	cancel()
	select {
	case err := <-finished:
		if err == nil {
			t.Fatal("blocked Baidu page returned success after cancellation")
		}
	case <-time.After(2 * time.Second):
		t.Fatal("Baidu page did not honor the scan context")
	}

	blocked = false
	count := 0
	last := ""
	for offset := 0; ; {
		rows, next, _, err := pager.ListScanPage(t.Context(), folder, offset)
		if err != nil || len(rows) == 0 {
			t.Fatalf("Baidu page at offset %d: %v", offset, err)
		}
		count += len(rows)
		last = rows[len(rows)-1].GetName()
		if next == 0 {
			break
		}
		offset = next
	}
	if count != total || last != "fixture-32000.flac" || len(pages) != 33 {
		t.Fatalf("got %d tracks, last %s, from %d pages", count, last, len(pages))
	}
	for page, offset := range pages {
		if offset != page*1000 {
			t.Fatalf("Baidu scan repeated or skipped an upstream page at %d: %d", page, offset)
		}
	}
}

func TestOpenListSavedSessionReauthStatus(t *testing.T) {
	rows := []struct {
		name   string
		status int
		body   string
		want   int
	}{
		{"stock-envelope", 200, `{"code":401,"message":"fixture-private-data"}`, openListReauthInitStatus},
		{"http-unauthorized", 401, `{}`, openListReauthInitStatus},
		{"directory-forbidden", 200, `{"code":403,"message":"fixture-private-data"}`, -6},
	}
	for _, tc := range rows {
		t.Run(tc.name, func(t *testing.T) {
			fixture := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
				if r.Method != http.MethodPost || r.URL.Path != "/api/fs/list" || r.Header.Get("Authorization") != "saved" {
					t.Error("mount did not use its original saved session for read-only validation")
				}
				w.Header().Set("Content-Type", "application/json")
				w.WriteHeader(tc.status)
				_, _ = io.WriteString(w, tc.body)
			}))
			defer fixture.Close()
			addition, err := json.Marshal(map[string]string{"url": fixture.URL, "vendor": "baidu", "token": "saved"})
			if err != nil {
				t.Fatal(err)
			}
			h, got := openStorage(initConfig{Driver: openListReadName, MountID: "fixture-restart", Addition: addition})
			if h != nil {
				h.release()
			}
			if got != tc.want {
				t.Fatalf("saved OpenList session error mapped to %d, want %d", got, tc.want)
			}
		})
	}
}

func assertOpenListGrantRejectsRedirect(t *testing.T, cfg initConfig, host, endpoint string) {
	t.Helper()
	installProviderTransport(t, transportFunc(func(req *http.Request) (*http.Response, error) {
		if req.URL.Host != host || req.URL.Path != endpoint {
			t.Fatalf("grant request followed a redirect or used an unapproved endpoint %s%s", req.URL.Host, req.URL.Path)
		}
		res := providerResponse(req, 307, "application/json", `{"state":true,"access_token":"fresh","refresh_token":"rotated"}`)
		res.Header.Set("Location", "https://unapproved.invalid/")
		return res, nil
	}))
	want := -6
	if host == "api.oplist.org" {
		want = openListRenewUnavailableInitStatus
	}
	if h, code := openStorage(cfg); code != want {
		if h != nil {
			h.release()
		}
		t.Fatalf("redirected grant returned %d", code)
	}
}

func TestTelecomPagingAndDownloadURL(t *testing.T) {
	if actual := telecomSignature("fixture-secret", "fresh", "/listFiles.action", "Sat, 27 Nov 2026 00:00:00 GMT"); actual != "F58FE856B99984DD4871CCC64985B1522D1368A3" {
		t.Fatal("public HMAC signature does not match independent vector")
	}
	pages := []string{}
	installProviderTransport(t, transportFunc(func(req *http.Request) (*http.Response, error) {
		if req.URL.Host != "api.cloud.189.cn" || req.URL.Scheme != "https" {
			return nil, fmt.Errorf("unexpected telecom origin")
		}
		switch req.URL.Path {
		case "/listFiles.action":
			if req.URL.Query().Get("folderId") != "123" {
				t.Error("explicit folder ID was not used")
			}
			page := req.URL.Query().Get("pageNum")
			pages = append(pages, page)
			entry := `<folder><id>43</id><name>disc</name></folder>`
			if page == "2" {
				entry = `<file><id>42</id><name>track.wav</name><size>4</size></file>`
			}
			return providerResponse(req, 200, "application/xml", `<listFiles><fileList><count>2</count>`+entry+`</fileList></listFiles>`), nil
		case "/getFileDownloadUrl.action":
			return providerResponse(req, 200, "application/xml", `<fileDownloadUrl>http://files.invalid/track.wav</fileDownloadUrl>`), nil
		}
		return nil, fmt.Errorf("unexpected telecom route")
	}))
	h, code := openStorage(initConfig{Driver: "189CloudOpen", Root: "123", Addition: json.RawMessage(`{"app_secret":"test-only","access_token":"test-only","root_folder_id":"456"}`)})
	if code != 0 {
		t.Fatal(code)
	}
	defer h.release()
	root, err := h.rootObject(t.Context())
	if err != nil {
		t.Fatal(err)
	}
	items, err := h.drv.List(t.Context(), root, model.ListArgs{})
	if err != nil || len(items) != 2 || !items[0].IsDir() || items[1].GetID() != "42" || !reflect.DeepEqual(pages, []string{"1", "2"}) {
		t.Fatalf("pagination: pages=%v err=%v", pages, err)
	}
	if _, _, err := h.fileLink(t.Context(), "track.wav"); err == nil {
		t.Fatal("insecure telecom download address was accepted")
	}
}

func TestCommercialMountIdentity(t *testing.T) {
	ctor, err := op.GetDriver("Onedrive")
	if err != nil {
		t.Fatal(err)
	}
	identity := func(mountID, token, scope string) *storageHandle {
		cfg := initConfig{Driver: "Onedrive", MountID: mountID, Addition: json.RawMessage(fmt.Sprintf(`{"client_id":"app","refresh_token":%q%s}`, token, scope))}
		d := ctor()
		if _, err := driverConfig(d, cfg); err != nil {
			t.Fatal(err)
		}
		h, err := newStorage(d, cfg)
		if err != nil {
			t.Fatal(err)
		}
		return h
	}
	first := identity("mount-one", "before", "")
	rotated := identity("mount-one", "after", `,"tenant":"common","region":"global"`)
	if rotated.sourceID != first.sourceID {
		t.Fatal("token rotation or explicit defaults changed mount identity")
	}
	ourTrack := sourceScheme + first.sourceID + "/track.wav"
	for _, other := range []*storageHandle{identity("mount-two", "before", ""), identity("mount-one", "before", `,"tenant":"consumers"`), identity("", "before", "")} {
		if _, err := other.relative(ourTrack); err == nil {
			t.Fatal("another authorization could resolve the stale queue item")
		}
	}
	for _, unsafe := range []string{"Thunder", "ThunderExpert", "139Yun", "189Cloud"} {
		if _, err := op.GetDriver(unsafe); err == nil {
			t.Errorf("unsupported upstream driver was registered: %s", unsafe)
		}
	}
	if _, code := openStorage(initConfig{Driver: "UC", Addition: json.RawMessage(`{"cookie":"x=1"}`)}); code == 0 {
		t.Error("unapproved upstream driver UC initialized")
	}
}

func TestCommercialLinkRenewal(t *testing.T) {
	for _, variant := range []string{"renewed", "expiredAgain", "differentETag", "differentID"} {
		t.Run(variant, func(t *testing.T) {
			var issued, reads int
			installProviderTransport(t, transportFunc(func(req *http.Request) (*http.Response, error) {
				switch req.URL.Host + req.URL.Path {
				case "api.cloud.189.cn/listFiles.action":
					id := "42"
					if variant == "differentID" && issued > 0 {
						id = "43"
					}
					return providerResponse(req, 200, "application/xml", `<listFiles><fileList><count>1</count><file><id>`+id+`</id><name>track.wav</name><size>4</size></file></fileList></listFiles>`), nil
				case "api.cloud.189.cn/getFileDownloadUrl.action":
					issued++
					return providerResponse(req, 200, "application/xml", fmt.Sprintf(`<fileDownloadUrl>https://files.invalid/%d</fileDownloadUrl>`, issued)), nil
				case "files.invalid/1", "files.invalid/2":
					reads++
					if reads == 2 || (reads == 3 && variant == "expiredAgain") {
						return providerResponse(req, 403, "text/plain", "expired"), nil
					}
					body, contentRange := "W", "bytes 0-0/4"
					if reads == 3 {
						body, contentRange = "AV", "bytes 1-2/4"
						if req.Header.Get("Range") != "bytes=1-2" || req.Header.Get("If-Match") != `"original"` {
							t.Error("renewal changed requested byte range or validator")
						}
					}
					reply := providerResponse(req, 206, "application/octet-stream", body)
					reply.Header.Set("Content-Range", contentRange)
					tag := `"original"`
					if reads == 3 && variant == "differentETag" {
						tag = `"changed"`
					}
					reply.Header.Set("ETag", tag)
					return reply, nil
				}
				return nil, fmt.Errorf("unexpected renewal route")
			}))
			h, code := openStorage(initConfig{Driver: "189CloudOpen", MountID: "renew-fixture", Addition: json.RawMessage(`{"app_secret":"test-only","access_token":"test-only"}`)})
			if code != 0 {
				t.Fatal(code)
			}
			defer h.release()
			link, size, version, err := h.openFileLink(t.Context(), "track.wav")
			if err != nil {
				t.Fatal(err)
			}
			r := rangeFile{mount: h, link: link, size: size, rel: "track.wav", version: version}
			defer func() { r.link.Close() }()
			var raw [2]byte
			if err = r.read(t.Context(), 0, raw[:1]); err != nil || raw[0] != 'W' {
				t.Fatalf("initial range: %v", err)
			}
			err = r.read(t.Context(), 1, raw[:])
			if variant == "renewed" && (err != nil || string(raw[:]) != "AV") {
				t.Fatalf("renewed range: %q %v", raw, err)
			}
			if variant != "renewed" && err == nil {
				t.Fatal("unsafe link renewal succeeded")
			}
			wantReads := 3
			if variant == "differentID" {
				wantReads = 2
			}
			if issued != 2 || reads != wantReads {
				t.Fatalf("renewal requested more than once: links=%d, reads=%d", issued, reads)
			}
		})
	}
}

// The Windows sync bridge scopes Local paths to a registered account identity.
func TestLocalSyncMountIdentity(t *testing.T) {
	root := `D:\fixture\registered-root`
	local := initConfig{Driver: "Local"}
	syncA := initConfig{Driver: "Local", MountID: "fixture-account-a"}
	syncB := initConfig{Driver: "Local", MountID: "fixture-account-b"}
	plainID := storageSourceID(nil, local, root)
	firstID := storageSourceID(nil, syncA, root)
	secondID := storageSourceID(nil, syncB, root)
	if firstID == plainID || secondID == firstID || storageSourceID(nil, syncA, root) != firstID {
		t.Fatal("different account registrations for the same root must have distinct, stable identities")
	}
}

func TestOpenListGrantFailureReasons(t *testing.T) {
	const secret = "fixture-private-token-and-path"
	cfg := initConfig{Driver: "BaiduNetdisk", Root: "/", MountID: "reason-fixture",
		Addition: json.RawMessage(`{"auth_source":"openlist","refresh_token":"fixture-private-token-and-path"}`)}
	for _, tc := range []struct {
		name, path, body, code string
		status, initStatus     int
	}{
		{"broker invalid grant", "/baiduyun/renewapi", `{"error":"invalid_grant","error_description":"` + secret + `"}`, "", 400, -9},
		{"broker ambiguous response", "/baiduyun/renewapi", `{"text":"` + secret + `"}`, "", 401, -14},
		{"broker forbidden", "/baiduyun/renewapi", "<html>" + secret + "</html>", "", 403, -14},
		{"broker gateway failure", "/baiduyun/renewapi", "<html>" + secret + "</html>", "", 502, -14},
		{"broker missing credentials", "/baiduyun/renewapi", `{"text":"` + secret + `"}`, "", 200, -14},
		{"broker rate limit", "/baiduyun/renewapi", `{"text":"` + secret + `"}`, "", 429, -11},
		{"broker DNS", "/baiduyun/renewapi", "", "", 0, -12},
		{"account check HTML", "/rest/2.0/xpan/nas", "<html>" + secret + "</html>", "", 200, -6},
		{"account check missing errno", "/rest/2.0/xpan/nas", `{"error_code":20017}`, "", 200, -6},
		{"account check non-numeric errno", "/rest/2.0/xpan/nas", `{"errno":"0"}`, "", 200, -6},
		{"root forbidden", "/rest/2.0/xpan/file", `{"text":"` + secret + `"}`, "openlist_permission_denied", 403, 0},
		{"root rate limit", "/rest/2.0/xpan/file", `{"text":"` + secret + `"}`, "openlist_rate_limited", 429, 0},
		{"root HTML", "/rest/2.0/xpan/file", "<html>" + secret + "</html>", "openlist_upstream_error", 200, 0},
		{"root unknown errno", "/rest/2.0/xpan/file", `{"errno":999999,"text":"` + secret + `"}`, "openlist_upstream_error", 200, 0},
		{"root DNS", "/rest/2.0/xpan/file", "", "openlist_network_error", 0, 0},
	} {
		t.Run(tc.name, func(t *testing.T) {
			installProviderTransport(t, transportFunc(func(req *http.Request) (*http.Response, error) {
				if req.URL.Path == tc.path {
					if tc.status == 0 {
						return nil, &net.DNSError{Err: secret, Name: secret}
					}
					return providerResponse(req, tc.status, "application/json", tc.body), nil
				}
				switch req.URL.Path {
				case "/baiduyun/renewapi":
					return providerResponse(req, 200, "application/json", `{"access_token":"fresh","refresh_token":"rotated"}`), nil
				case "/rest/2.0/xpan/nas":
					return providerResponse(req, 200, "application/json", `{"errno":0,"vip_type":0}`), nil
				default:
					t.Fatal("unexpected upstream endpoint")
					return nil, nil
				}
			}))
			h, status := openStorage(cfg)
			if status != tc.initStatus {
				t.Fatalf("initializer status %d, want %d", status, tc.initStatus)
			}
			if h == nil {
				return
			}
			// Register through the same handle table as rlcloud_init and read
			// the real C ABI response. C.GoString is unavailable in _test.go.
			id := rlcloud_init(nil)
			id = 32100
			handlesMu.Lock()
			handles[int(id)] = h
			handlesMu.Unlock()
			defer rlcloud_close(id)
			raw := rlcloud_list(id, nil)
			defer rlcloud_free_string(raw)
			var encoded []byte
			for i := 0; ; i++ {
				b := *(*byte)(unsafe.Add(unsafe.Pointer(raw), i))
				if b == 0 {
					break
				}
				encoded = append(encoded, b)
			}
			var reply struct {
				OK   bool
				Code string
			}
			if json.Unmarshal(encoded, &reply) != nil || reply.OK || reply.Code != tc.code || strings.Contains(string(encoded), secret) {
				t.Fatal("ABI did not return the expected safe failure reason")
			}
		})
	}
}

func TestOpenList115GrantHTTPFailures(t *testing.T) {
	cfg := initConfig{Driver: "115 Open", Root: "0", MountID: "reason-fixture",
		Addition: json.RawMessage(`{"auth_source":"openlist","access_token":"fixture-access","refresh_token":"fixture-refresh"}`)}
	for _, tc := range []struct{ http, init int }{{403, -10}, {429, -11}, {503, -6}} {
		t.Run(fmt.Sprint(tc.http), func(t *testing.T) {
			installProviderTransport(t, transportFunc(func(req *http.Request) (*http.Response, error) {
				if req.URL.Host != "proapi.115.com" || req.URL.Path != "/open/user/info" {
					t.Fatal("unexpected upstream endpoint")
				}
				return providerResponse(req, tc.http, "text/html", "fixture-private-body"), nil
			}))
			if _, status := openStorage(cfg); status != tc.init {
				t.Fatalf("initializer status %d, want %d", status, tc.init)
			}
		})
	}
}

func TestOpenListBaiduSuppliedAccessAndRestart(t *testing.T) {
	for _, tc := range []struct {
		name     string
		status   int
		errno    int
		renewals int
		want     int
	}{
		{"working access", 200, 0, 0, 0},
		{"expired access", 200, 20016, 1, 0},
		{"invalid access", 200, 20017, 1, 0},
		{"HTTP 400 with invalid access", 400, 20017, 1, 0},
		{"HTTP 400 with unknown errno", 400, 999999, 0, -6},
		{"ambiguous access denial can recover", 200, -6, 1, 0},
		{"business rate limit", 200, 31034, 0, -11},
		{"async task code never renews", 200, 111, 0, -6},
		{"HTTP unauthorized", 401, 0, 1, 0},
		{"insufficient permission", 403, 0, 0, -10},
	} {
		t.Run(tc.name, func(t *testing.T) {
			renewals := 0
			installProviderTransport(t, transportFunc(func(req *http.Request) (*http.Response, error) {
				token := req.URL.Query().Get("access_token")
				switch req.Method + " " + req.URL.Host + req.URL.Path {
				case "GET api.oplist.org/baiduyun/renewapi":
					renewals++
					if renewals > tc.renewals || !brokerGrantQuery("baiduyun_go")(req) {
						t.Fatal("unexpected renewal request")
					}
					return providerResponse(req, 200, "application/json", `{"access_token":"fresh","refresh_token":"rotated"}`), nil
				case "GET pan.baidu.com/rest/2.0/xpan/nas":
					if token == "old-access" && (tc.status != 200 || tc.errno != 0) {
						return providerResponse(req, tc.status, "application/json", fmt.Sprintf(`{"errno":%d}`, tc.errno)), nil
					}
					if token != "old-access" && token != "fresh" {
						t.Fatal("Baidu user check omitted the supplied access token")
					}
					return providerResponse(req, 200, "application/json", `{"errno":0}`), nil
				case "GET pan.baidu.com/rest/2.0/xpan/file":
					if (tc.renewals == 1 && token != "fresh") || (tc.renewals == 0 && token != "old-access") {
						t.Fatal("Baidu root listing did not use the active access token")
					}
					return providerResponse(req, 200, "application/json", `{"errno":0,"list":[]}`), nil
				default:
					t.Fatal("unexpected upstream endpoint")
					return nil, nil
				}
			}))
			cfg := initConfig{Driver: "BaiduNetdisk", Root: "/", MountID: "restart-fixture",
				Addition: json.RawMessage(`{"auth_source":"openlist","access_token":"old-access","refresh_token":"old"}`)}
			h, status := openStorage(cfg)
			if status != tc.want || renewals != tc.renewals {
				t.Fatalf("init %d and %d renewals, want %d and %d", status, renewals, tc.want, tc.renewals)
			}
			if h == nil {
				return
			}
			defer h.release()
			root, err := h.rootObject(t.Context())
			if err != nil {
				t.Fatal(err)
			}
			if _, err := h.drv.List(t.Context(), root, model.ListArgs{}); err != nil {
				t.Fatal("could not list with active token")
			}
			snapshot, err := h.rotatedTokens()
			if err != nil {
				t.Fatal(err)
			}
			if tc.renewals == 0 {
				if len(snapshot) != 0 {
					t.Fatal("unchanged credentials should not be rotated")
				}
				return
			}
			if !reflect.DeepEqual(snapshot, map[string]string{"access_token": "fresh", "refresh_token": "rotated"}) {
				t.Fatal("rotation must save both credentials")
			}
			snapshot["auth_source"] = "openlist"
			cfg.Addition, err = json.Marshal(snapshot)
			if err != nil {
				t.Fatal(err)
			}
			reopened, status := openStorage(cfg)
			if status != 0 || renewals != 1 {
				t.Fatal("reopening must reuse the persisted access token")
			}
			defer reopened.release()
			root, err = reopened.rootObject(t.Context())
			if err != nil {
				t.Fatal(err)
			}
			if _, err := reopened.drv.List(t.Context(), root, model.ListArgs{}); err != nil {
				t.Fatal("could not list with persisted access token")
			}
		})
	}
}

func TestOpenListBaiduNeverRenewsTwiceForOneAccountCheck(t *testing.T) {
	for _, addition := range []string{
		`{"auth_source":"openlist","refresh_token":"old"}`,
		`{"auth_source":"openlist","refresh_token":"old","access_token":"old-access"}`,
	} {
		t.Run(fmt.Sprint(len(addition)), func(t *testing.T) {
			renewals := 0
			installProviderTransport(t, transportFunc(func(req *http.Request) (*http.Response, error) {
				switch req.URL.Path {
				case "/baiduyun/renewapi":
					renewals++
					return providerResponse(req, 200, "application/json", `{"access_token":"fresh","refresh_token":"rotated"}`), nil
				case "/rest/2.0/xpan/nas":
					return providerResponse(req, 200, "application/json", `{"errno":-6}`), nil
				default:
					t.Fatal("unexpected upstream request")
					return nil, nil
				}
			}))
			cfg := initConfig{Driver: "BaiduNetdisk", Root: "/", MountID: "reject-fixture", Addition: json.RawMessage(addition)}
			if h, status := openStorage(cfg); h != nil || status != openListAccessRejectedInitStatus || renewals != 1 {
				t.Fatal("Baidu authentication failure after one renewal must remain distinct from invalid_grant")
			}
		})
	}
}
