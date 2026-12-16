// SPDX-License-Identifier: GPL-3.0-or-later
//go:build windows

package main

import (
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"os"
	"strconv"
	"strings"
	"sync"
	"testing"

	"github.com/OpenListTeam/OpenList/v4/internal/model"
	"github.com/OpenListTeam/OpenList/v4/internal/op"
)

const testStockPassword = "synthetic-admin-password"
const testStockInitial = "synthetic-ali-grant"

type stockFixture struct {
	mu                        sync.Mutex
	server                    *httptest.Server
	t                         *testing.T
	store                     map[uint]model.Storage
	users                     map[uint]model.User
	createCount, requestCount int
	failCreate, rotateOnError bool
}

func newStockFixture(t *testing.T) *stockFixture {
	t.Helper()
	f := &stockFixture{t: t, store: map[uint]model.Storage{
		1: {ID: 1, Driver: "Local", MountPath: "/independent", Remark: "manual"},
	}, users: map[uint]model.User{
		1: {ID: 1, Username: "guest", Role: model.GUEST},
		2: {ID: 2, Username: "independent", Role: model.GENERAL, BasePath: "/independent"},
	}}
	f.server = httptest.NewServer(http.HandlerFunc(f.serve))
	t.Cleanup(f.server.Close)
	return f
}

func (f *stockFixture) config(id, root, refresh string) initConfig {
	addition, _ := json.Marshal(map[string]string{"auth_source": "openlist", "refresh_token": refresh})
	return initConfig{Driver: aliStockName, DataDir: f.t.TempDir(), MountID: id, Root: root, Addition: addition,
		StockRuntime: &stockRuntime{URL: f.server.URL, AdminPassword: testStockPassword, PID: uint32(os.Getpid())}}
}

func (f *stockFixture) serve(w http.ResponseWriter, r *http.Request) {
	f.mu.Lock()
	defer f.mu.Unlock()
	f.requestCount++
	reply := func(code int, data any) {
		w.Header().Set("Content-Type", "application/json")
		_ = json.NewEncoder(w).Encode(map[string]any{"code": code, "data": data})
	}
	decode := func(dst any) {
		if json.NewDecoder(r.Body).Decode(dst) != nil {
			f.t.Error("stock fixture received malformed JSON")
		}
	}
	identifier, _ := strconv.ParseUint(r.URL.Query().Get("id"), 10, 32)
	id := uint(identifier)
	auth := r.Header.Get("Authorization")
	path := r.URL.Path
	if path == "/api/auth/login" {
		var login map[string]string
		decode(&login)
		if login["username"] == "admin" && login["password"] == testStockPassword {
			reply(200, map[string]string{"token": "stock-admin-session"})
			return
		}
		for _, u := range f.users {
			if u.Username == login["username"] && u.Password == login["password"] && u.Role == model.GENERAL {
				reply(200, map[string]string{"token": "user-" + u.Username})
				return
			}
		}
		reply(401, nil)
		return
	}
	if strings.HasPrefix(path, "/api/fs/") {
		var input map[string]any
		decode(&input)
		var reader model.User
		for _, u := range f.users {
			if auth == "user-"+u.Username {
				reader = u
				break
			}
		}
		if reader.ID == 0 || reader.Permission != 0 || reader.Role != model.GENERAL || !strings.HasPrefix(reader.BasePath, "/rlplayer-") {
			f.t.Error("file API was invoked without the private reader")
			reply(401, nil)
			return
		}
		if path == "/api/fs/list" {
			if input["path"] != "/" {
				f.t.Error("reader list is not mount-relative")
			}
			if f.rotateOnError {
				f.rotateOnError = false
				for id, m := range f.store {
					if m.MountPath == reader.BasePath {
						f.setRefresh(&m, "synthetic-after-read-error")
						f.store[id] = m
					}
				}
				reply(500, nil)
				return
			}
			reply(200, map[string]any{"total": 1, "content": []any{map[string]any{"name": "音乐 & A.wav", "size": 4}}})
			return
		}
		if path == "/api/fs/get" && input["path"] == "/音乐 & A.wav" {
			reply(200, map[string]any{"name": "音乐 & A.wav", "size": 4, "raw_url": "https://files.invalid/media?sign=fixture"})
			return
		}
		reply(400, nil)
		return
	}
	if path == "/api/me" && strings.HasPrefix(auth, "user-") {
		for _, user := range f.users {
			if auth == "user-"+user.Username {
				user.Password = ""
				reply(200, user)
				return
			}
		}
	}
	if auth != "stock-admin-session" {
		f.t.Error("admin API omitted scoped authentication")
		reply(401, nil)
		return
	}
	switch path {
	case "/api/me":
		reply(200, model.User{Username: "admin", Role: model.ADMIN})
	case "/api/admin/user/list":
		var rows []model.User
		for _, row := range f.users {
			rows = append(rows, row)
		}
		reply(200, map[string]any{"total": len(rows), "content": rows})
	case "/api/admin/user/update":
		var u model.User
		decode(&u)
		if u.Role != model.GUEST || !u.Disabled {
			f.t.Error("guest disabling changed role or did not disable access")
		}
		f.users[u.ID] = u
		reply(200, nil)
	case "/api/admin/user/create":
		var u model.User
		decode(&u)
		if u.Role != model.GENERAL || u.Permission != 0 || !strings.HasPrefix(u.BasePath, "/rlplayer-") {
			f.t.Error("reader does not have a distinct read-only scope")
		}
		u.ID = uint(100 + f.createCount)
		f.users[u.ID] = u
		reply(200, nil)
	case "/api/admin/user/get":
		reply(200, f.users[id])
	case "/api/admin/user/delete":
		if id <= 2 {
			f.t.Error("cleanup touched an unrelated user")
		}
		delete(f.users, id)
		reply(200, nil)
	case "/api/admin/storage/create":
		var m model.Storage
		decode(&m)
		f.createCount++
		m.ID = uint(10 + f.createCount)
		var opts map[string]any
		_ = json.Unmarshal([]byte(m.Addition), &opts)
		if !f.users[1].Disabled || m.Driver != aliDriver || m.WebProxy || !m.DisableIndex ||
			opts["use_online_api"] != true || opts["api_url_address"] != aliStockRenewURL || opts["client_secret"] != nil ||
			opts["refresh_token"] != testStockInitial {
			f.t.Error("stock received incorrect driver parameters or guest was still enabled")
		}
		f.setRefresh(&m, "synthetic-rotated-at-mount")
		f.store[m.ID] = m
		if f.failCreate {
			reply(500, map[string]uint{"id": m.ID})
			return
		}
		reply(200, map[string]uint{"id": m.ID})
	case "/api/admin/storage/list":
		var rows []model.Storage
		for _, row := range f.store {
			rows = append(rows, row)
		}
		reply(200, map[string]any{"total": len(rows), "content": rows})
	case "/api/admin/storage/get":
		reply(200, f.store[id])
	case "/api/admin/storage/delete":
		if id <= 1 {
			f.t.Error("cleanup touched a manual mount")
		}
		delete(f.store, id)
		reply(200, nil)
	default:
		f.t.Error("the bridge requested an unexpected stock API")
		reply(404, nil)
	}
}

func (f *stockFixture) setRefresh(m *model.Storage, value string) {
	var a map[string]any
	_ = json.Unmarshal([]byte(m.Addition), &a)
	a["refresh_token"] = value
	data, _ := json.Marshal(a)
	m.Addition = string(data)
}

func (f *stockFixture) totals() (created, mounts, users int) {
	f.mu.Lock()
	defer f.mu.Unlock()
	return f.createCount, len(f.store), len(f.users)
}

func TestOpenListAliStockSharesOnlyTheSameMount(t *testing.T) {
	f := newStockFixture(t)
	cfg := f.config("one-mount", "vendor-root", testStockInitial)
	ctor, err := op.GetDriver(cfg.Driver)
	if err != nil {
		t.Fatal(err)
	}
	probe := ctor()
	offline := cfg
	offline.StockRuntime = nil
	if _, err := driverConfig(probe, offline); err != nil {
		t.Fatal(err)
	}
	source := storageSourceID(probe, offline, storageRoot(probe, offline.Root))
	type outcome struct {
		handle *storageHandle
		code   int
	}
	opened := make(chan outcome, 2)
	for range 2 {
		go func() {
			h, code := openStorage(cfg)
			opened <- outcome{h, code}
		}()
	}
	first, reused := <-opened, <-opened
	if first.code != 0 || reused.code != 0 {
		t.Fatalf("concurrent Ali bridge initialization returned %d/%d", first.code, reused.code)
	}
	h, second := first.handle, reused.handle
	if h.sourceID != source {
		t.Fatal("live runtime changed persistent queue identity")
	}
	created, mounts, users := f.totals()
	if second.sourceID != source || created != 1 || mounts != 2 || users != 3 {
		t.Fatal("same mount was not shared")
	}
	second.release()
	wrong := f.config("one-mount", "vendor-other", testStockInitial)
	if _, code := openStorage(wrong); code != -6 {
		t.Fatalf("conflicting mount was reused: %d", code)
	}
	independent := f.config("another-mount", "vendor-root", testStockInitial)
	other, code := openStorage(independent)
	created, mounts, users = f.totals()
	if code != 0 || other.sourceID == source || created != 2 || mounts != 3 || users != 4 {
		t.Fatal("separate grant was not isolated")
	}
	other.release()
	ctx := t.Context()
	root, err := h.rootObject(ctx)
	if err != nil {
		t.Fatal(err)
	}
	items, err := h.drv.List(ctx, root, model.ListArgs{})
	if err != nil || len(items) != 1 || items[0].GetName() != "音乐 & A.wav" {
		t.Fatal("reader did not list the private mount")
	}
	link, _, err := h.fileLink(ctx, "音乐 & A.wav")
	if err != nil || len(link.Header) != 0 || link.URL != "https://files.invalid/media?sign=fixture" {
		t.Fatal("reader did not obtain a separate signed media URL")
	}
	defer link.Close()
	f.mu.Lock()
	f.rotateOnError = true
	f.mu.Unlock()
	if _, err := h.drv.List(ctx, root, model.ListArgs{}); err == nil {
		t.Fatal("upstream failure was accepted")
	}
	rotated, err := h.rotatedTokens()
	if err != nil || len(rotated) != 1 || rotated["refresh_token"] != "synthetic-after-read-error" {
		t.Fatal("read error discarded the most recently rotated token")
	}
	h.release()
	_, mounts, users = f.totals()
	if mounts != 1 || users != 2 {
		t.Fatal("closing the last handle failed to clean up only its stock rows")
	}
}

func TestOpenListAliStockCleansFailedNativeMount(t *testing.T) {
	f := newStockFixture(t)
	f.failCreate = true
	h, code := openStorage(f.config("failed-mount", "root", testStockInitial))
	if code != 0 || h == nil {
		t.Fatalf("failed rotation snapshot handle missing: %d", code)
	}
	defer h.release()
	root, _ := h.rootObject(t.Context())
	if _, err := h.drv.List(t.Context(), root, model.ListArgs{}); err == nil {
		t.Fatal("failed stock mount became browseable")
	}
	tokens, err := h.rotatedTokens()
	if err != nil || len(tokens) != 1 || tokens["refresh_token"] != "synthetic-rotated-at-mount" {
		t.Fatal("failed init dropped a rotated token")
	}
	_, mounts, users := f.totals()
	if mounts != 1 || users != 2 {
		t.Fatal("cleanup left an orphan or touched an unrelated object")
	}
}

func TestOpenListAliStockRejectsWrongPIDBeforeHTTP(t *testing.T) {
	f := newStockFixture(t)
	cfg := f.config("pid-check", "root", testStockInitial)
	cfg.StockRuntime.PID = ^uint32(0)
	_, code := openStorage(cfg)
	f.mu.Lock()
	requests := f.requestCount
	f.mu.Unlock()
	if code != -6 || requests != 0 {
		t.Fatal("unowned HTTP process received a request")
	}
}
