// SPDX-License-Identifier: GPL-3.0-or-later
package main

import (
	"context"
	"encoding/json"
	"fmt"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"

	"github.com/OpenListTeam/OpenList/v4/internal/model"
	"github.com/OpenListTeam/OpenList/v4/internal/op"
)

func TestOpenListReadOnlyMount(t *testing.T) {
	const root = "/已挂载/音乐"
	const song = "原声 & 曲目.wav"
	const payload = "known-openlist-file-bytes"
	const metadataPassword = "fixture-directory-key"
	const token = "fixture-session-token"
	send := func(w http.ResponseWriter, code int, value any) {
		_ = json.NewEncoder(w).Encode(map[string]any{"code": code, "data": value})
	}
	fixture := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.Method == http.MethodGet && r.URL.Path == "/prefix/p/song.wav" {
			if r.URL.Query().Get("sign") != "fixture-signature" || r.Header.Get("Authorization") != "" ||
				r.Header.Get("Cookie") != "" || r.Header.Get("Password") != "" {
				t.Error("signed download used incorrect authorization")
			}
			http.ServeContent(w, r, song, time.Time{}, strings.NewReader(payload))
			return
		}
		if r.Method != http.MethodPost {
			t.Errorf("unexpected OpenList method %s", r.Method)
			w.WriteHeader(http.StatusMethodNotAllowed)
			return
		}
		if r.URL.Path == "/prefix/api/auth/login" {
			var login map[string]string
			if json.NewDecoder(r.Body).Decode(&login) != nil || login["username"] != "listener" ||
				login["password"] != "fixture-password" || login["otp_code"] != "123456" ||
				r.Header.Get("Authorization") != "" {
				send(w, 401, nil)
				return
			}
			send(w, 200, map[string]string{"token": token})
			return
		}
		var req struct {
			Path, Password string
			Page           int `json:"page"`
			PerPage        int `json:"per_page"`
		}
		if json.NewDecoder(r.Body).Decode(&req) != nil || req.Password != metadataPassword ||
			r.Header.Get("Authorization") != token {
			send(w, 403, nil)
			return
		}
		switch r.URL.Path {
		case "/prefix/api/fs/list":
			if req.Path != root || req.Page < 1 || req.PerPage < 1 {
				send(w, 404, nil)
				return
			}
			const total = openListPageSize + 1
			var entries []openListObject
			start := (req.Page - 1) * req.PerPage
			for i := start; i < min(start+req.PerPage, total); i++ {
				name := fmt.Sprintf("fixture-%03d.flac", i)
				if i == openListPageSize {
					name = song
				}
				entries = append(entries, openListObject{Name: name, Size: int64(len(payload))})
			}
			send(w, 200, openListPage{Content: entries, Total: total})
		case "/prefix/api/fs/get":
			if req.Path != root+"/"+song {
				send(w, 404, nil)
				return
			}
			send(w, 200, openListObject{Name: song, Size: int64(len(payload)), RawURL: "/prefix/p/song.wav?sign=fixture-signature"})
		default:
			w.WriteHeader(http.StatusNotFound)
		}
	}))
	defer fixture.Close()
	cfg := initConfig{Driver: openListReadName, Root: root + "/", MountID: "fixture-account-1", DataDir: t.TempDir()}
	newAddition := func(vendor, username, password, otp, sessionToken string) json.RawMessage {
		raw, _ := json.Marshal(map[string]string{
			"url": fixture.URL + "/prefix/", "vendor": vendor, "username": username, "password": password,
			"otp_code": otp, "token": sessionToken, "meta_password": metadataPassword,
		})
		return raw
	}
	cfg.Addition = newAddition("baidu", "listener", "fixture-password", "123456", "")
	h, status := openStorage(cfg)
	if status != 0 {
		t.Fatalf("openStorage = %d", status)
	}
	defer h.release()
	mount := h.drv.(*openListRead)
	if mount.addition.Password != "" || mount.addition.OTPCode != "" {
		t.Fatal("one-time login fields survived initialization")
	}
	changed, err := h.rotatedTokens()
	if err != nil || len(changed) != 1 || changed["token"] != token {
		t.Fatal("new session token did not reach configuration snapshot")
	}
	ctx := t.Context()
	dir, err := h.rootObject(ctx)
	if err != nil {
		t.Fatal(err)
	}
	items, err := mount.List(ctx, dir, model.ListArgs{})
	if err != nil || len(items) != openListPageSize+1 || items[openListPageSize].GetName() != song {
		t.Fatalf("second page missing, item count %d, error %v", len(items), err)
	}
	link, size, version, err := h.openFileLink(ctx, song)
	if err != nil || size != int64(len(payload)) || version.id != root+"/"+song {
		t.Fatalf("single file lookup returned size %d with error %v", size, err)
	}
	defer link.Close()
	r := rangeFile{link: link, size: size}
	data := make([]byte, 9)
	if err = r.read(ctx, 6, data); err != nil || string(data) != payload[6:15] {
		t.Fatalf("file byte range mismatch: %q, %v", data, err)
	}
	reopen := func(config initConfig) string {
		t.Helper()
		ctor, err := op.GetDriver(config.Driver)
		if err != nil {
			t.Fatal(err)
		}
		d := ctor()
		if _, err := driverConfig(d, config); err != nil {
			t.Fatal(err)
		}
		return storageSourceID(d, config, storageRoot(d, config.Root))
	}
	cfg.Addition = newAddition("baidu", "listener", "", "", "rotated")
	if reopen(cfg) != h.sourceID {
		t.Fatal("rotating the token changed the source identity")
	}
	other := cfg
	other.MountID = "fixture-account-2"
	if reopen(other) == h.sourceID {
		t.Fatal("accounts shared the source identity")
	}
	other = cfg
	other.Root = "/另一个挂载"
	if reopen(other) == h.sourceID {
		t.Fatal("mount roots shared the source identity")
	}
	other = cfg
	other.Addition = newAddition("xunlei", "listener", "", "", "rotated")
	if reopen(other) == h.sourceID {
		t.Fatal("vendors shared the source identity")
	}
	other = cfg
	other.Addition = newAddition("baidu", "different-account", "", "", "rotated")
	if reopen(other) == h.sourceID {
		t.Fatal("changing the OpenList account name reused the source identity")
	}
	if _, err := mount.Get(ctx, "/../outside.wav"); err == nil {
		t.Fatal("a selection could escape its mount")
	}
	badRoot := cfg
	badRoot.Root = "/unavailable"
	if _, status := openStorage(badRoot); status != -6 {
		t.Fatalf("missing root accepted, status %d", status)
	}
}

func TestOpenListTransportScope(t *testing.T) {
	target := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		t.Error("OpenList API forwarded a request across an origin redirect")
		w.WriteHeader(http.StatusBadRequest)
	}))
	defer target.Close()
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		http.Redirect(w, r, target.URL, http.StatusTemporaryRedirect)
	}))
	defer server.Close()
	d := &openListRead{addition: openListAddition{Address: server.URL, Vendor: "quark", Token: "fixture-token"}}
	d.addition.RootFolderPath = "/music"
	if err := d.Init(t.Context()); err == nil {
		t.Fatal("redirected OpenList API was accepted")
	}
	for _, base := range []string{"http://openlist.example.invalid", "https://user:secret@openlist.example.invalid"} {
		d.addition.Address = base
		if err := d.validate(); err == nil {
			t.Fatalf("unsafe instance origin accepted")
		}
	}
	d.addition.Address = server.URL
	if err := d.validate(); err != nil {
		t.Fatal(err)
	}
	for _, raw := range []string{target.URL + "/song", "https://user:secret@fixture.invalid/song", "file:///song"} {
		item := openListObject{Name: "song", RawURL: raw}.entry("/music/song")
		if _, err := d.Link(context.Background(), item, model.LinkArgs{}); err == nil {
			t.Fatal("unsafe raw file URL accepted")
		}
	}
	item := openListObject{Name: "song", RawURL: "https://cdn.example.invalid/song?sign=example"}.entry("/music/song")
	link, err := d.Link(context.Background(), item, model.LinkArgs{})
	if err != nil || len(link.Header) != 0 {
		t.Fatalf("HTTPS download should use its separate signed link: %v", err)
	}
}
