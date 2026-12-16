// SPDX-License-Identifier: GPL-3.0-or-later
package main

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"net/http"
	"os"
	"reflect"
	"strconv"
	"strings"
	"testing"
	"time"

	"github.com/OpenListTeam/OpenList/v4/internal/errs"
	"github.com/OpenListTeam/OpenList/v4/internal/model"
)

type baiduTreePager interface {
	ListTreePage(context.Context, string, uint64) ([]model.Obj, uint64, error)
}

func TestBaiduTreePageRejectsMalformedPermissionOrThrottle(t *testing.T) {
	const root = "/Music/picked"
	for _, fixture := range []struct {
		name  string
		body  string
		http  int
		start uint64
		want  error
	}{
		{name: "missing has_more", body: `{"errno":0,"list":[]}`, want: errs.CloudUpstream},
		{name: "missing cursor", body: `{"errno":0,"has_more":1,"list":[]}`, want: errs.CloudUpstream},
		{name: "looping cursor", body: `{"errno":0,"has_more":1,"cursor":91,"list":[]}`, start: 91, want: errs.CloudUpstream},
		{name: "null items", body: `{"errno":0,"has_more":0,"list":null}`, want: errs.CloudUpstream},
		{name: "sibling prefix", body: `{"errno":0,"has_more":0,"list":[{"path":"/Music/picked-other/boundary.flac"}]}`, want: errs.CloudUpstream},
		{name: "traversal", body: `{"errno":0,"has_more":0,"list":[{"path":"/Music/picked/../leak.flac"}]}`, want: errs.CloudUpstream},
		{name: "scope refused", body: `{"errno":-6}`, want: errs.CloudPermission},
		{name: "HTTP forbidden", http: 403, body: `{}`, want: errs.CloudPermission},
		{name: "business throttle", body: `{"errno":31034}`, want: errs.CloudRateLimit},
		{name: "retry-after", http: 429, body: `{}`, want: errs.CloudRateLimit},
	} {
		t.Run(fixture.name, func(t *testing.T) {
			requests := 0
			installProviderTransport(t, transportFunc(func(req *http.Request) (*http.Response, error) {
				switch req.URL.Query().Get("method") {
				case "uinfo":
					return providerResponse(req, 200, "application/json", `{"errno":0,"vip_type":0}`), nil
				case "listall":
					requests++
					status := 200
					if fixture.http != 0 {
						status = fixture.http
					}
					reply := providerResponse(req, status, "application/json", fixture.body)
					reply.Header.Set("Retry-After", "3")
					return reply, nil
				default:
					t.Fatal("scope errors and throttling must not send a renewal or early retry")
					return nil, errs.CloudUpstream
				}
			}))
			h, code := openStorage(initConfig{Driver: "BaiduNetdisk", Root: "/Music", MountID: "fixture-failures",
				Addition: json.RawMessage(`{"auth_source":"openlist","refresh_token":"fixture-refresh","access_token":"fixture-access"}`)})
			if code != 0 {
				t.Fatalf("fixture mount failed: %d", code)
			}
			defer h.release()
			driver := h.drv.(baiduTreePager)
			if _, _, err := driver.ListTreePage(t.Context(), "/NotSelected", 0); !errors.Is(err, errs.CloudPermission) || requests != 0 {
				t.Fatalf("out-of-mount request was not blocked: %v", err)
			}
			rows, next, err := driver.ListTreePage(t.Context(), root, fixture.start)
			if !errors.Is(err, fixture.want) || len(rows) != 0 || next != 0 || requests != 1 {
				t.Fatalf("unexpected failure semantics: %v, rows=%d next=%d requests=%d", err, len(rows), next, requests)
			}
			if fixture.want == errs.CloudRateLimit {
				_, _, err := driver.ListTreePage(t.Context(), root, 0)
				if !errors.Is(err, errs.CloudRateLimit) || requests != 1 {
					t.Fatal("Retry-After did not suppress another attempt")
				}
			}
		})
	}
}

func TestBaiduTreeScanManyDirectories(t *testing.T) {
	const (
		root    = "/音乐/选中"
		folders = 1053
		tracks  = 20000
	)
	delay := 2 * time.Millisecond
	if value := os.Getenv("RLPLAYER_TEST_TREE_PAGE_DELAY_MS"); value != "" {
		milliseconds, err := strconv.Atoi(value)
		if err != nil || milliseconds < 0 || milliseconds > 500 {
			t.Fatal("invalid fixture page delay")
		}
		delay = time.Duration(milliseconds) * time.Millisecond
	}
	mode := os.Getenv("RLPLAYER_TEST_TREE_MODE")
	type item struct {
		ID       int    `json:"fs_id"`
		Path     string `json:"path"`
		Name     string `json:"server_filename"`
		Folder   int    `json:"isdir"`
		Category int    `json:"category"`
	}
	tree := make([]item, 0, folders+tracks)
	children := make(map[string][]item)
	for n := range folders {
		name := fmt.Sprintf("专辑-%04d", n)
		dir := root + "/" + name
		folder := item{ID: n + 1, Path: dir, Name: name, Folder: 1, Category: 6}
		children[root] = append(children[root], folder)
		tree = append(tree, folder)
		for i := n; i < tracks; i += folders {
			format := []string{"flac", "dsf", "dff", "wav", "opus"}[i%5]
			title := fmt.Sprintf("曲目-%05d.%s", i, format)
			file := item{ID: folders + i + 1, Path: dir + "/" + title, Name: title, Category: 6}
			children[dir] = append(children[dir], file)
			tree = append(tree, file)
		}
	}
	var normalCalls, recursiveCalls int
	var cursors []uint64
	const cursorBase = uint64(9007199254750101)
	key := func(i int) uint64 { return cursorBase + uint64(i*13) }
	installProviderTransport(t, transportFunc(func(req *http.Request) (*http.Response, error) {
		q := req.URL.Query()
		var body []byte
		switch q.Get("method") {
		case "uinfo":
			body = []byte(`{"errno":0,"vip_type":0}`)
		case "list":
			normalCalls++
			name := q.Get("dir")
			if name != root && !strings.HasPrefix(name, root+"/") {
				t.Fatalf("ordinary listing escaped selected folder: %s", name)
			}
			time.Sleep(delay)
			rows := children[name]
			first, _ := strconv.Atoi(q.Get("start"))
			last := min(first+1000, len(rows))
			body, _ = json.Marshal(map[string]any{"errno": 0, "list": rows[first:last]})
		case "listall":
			recursiveCalls++
			if req.URL.Host != "pan.baidu.com" || req.URL.Path != "/rest/2.0/xpan/multimedia" ||
				q.Get("path") != root || q.Get("recursion") != "1" || q.Get("limit") != "1000" ||
				q.Get("category") != "" || q.Get("ctime") != "" || q.Get("mtime") != "" {
				t.Fatalf("incorrect recursive request: method or scope")
			}
			time.Sleep(delay)
			cursor, err := strconv.ParseUint(q.Get("start"), 10, 64)
			if err != nil {
				t.Fatal(err)
			}
			cursors = append(cursors, cursor)
			first := 0
			if cursor != 0 {
				if cursor < cursorBase || (cursor-cursorBase)%13 != 0 {
					t.Fatal("cursor was interpreted as a file offset")
				}
				first = int((cursor - cursorBase) / 13)
			}
			last := min(first+1000, len(tree))
			next, more := uint64(0), 0
			if last < len(tree) {
				next, more = key(last), 1
			}
			body, _ = json.Marshal(map[string]any{"errno": 0, "list": tree[first:last], "cursor": next, "has_more": more})
		default:
			t.Fatal("unexpected Baidu endpoint")
		}
		return providerResponse(req, 200, "application/json", string(body)), nil
	}))
	h, code := openStorage(initConfig{Driver: "BaiduNetdisk", Root: "/音乐", MountID: "fixture-recursive",
		Addition: json.RawMessage(`{"auth_source":"openlist","refresh_token":"fixture-refresh","access_token":"fixture-access"}`)})
	if code != 0 {
		t.Fatalf("fixture mount failed: %d", code)
	}
	defer h.release()
	normal := h.drv.(interface {
		ListScanPage(context.Context, string, int) ([]model.Obj, int, int, error)
	})
	ordinary := make(map[string]string)
	if mode != "recursive" {
		queue := []string{root}
		started := time.Now()
		var first time.Duration
		for len(queue) > 0 {
			dir := queue[0]
			queue = queue[1:]
			for offset := 0; ; {
				rows, next, _, err := normal.ListScanPage(t.Context(), dir, offset)
				if err != nil {
					t.Fatal(err)
				}
				for _, row := range rows {
					if row.IsDir() {
						queue = append(queue, row.GetPath())
					} else {
						if first == 0 {
							first = time.Since(started)
						}
						ordinary[row.GetPath()] = row.GetID()
					}
				}
				if next == 0 {
					break
				}
				offset = next
			}
		}
		t.Logf("directory baseline: %d folders, %d records, %d requests, delay=%s, first batch=%s, elapsed=%s",
			folders, len(ordinary), normalCalls, delay, first, time.Since(started))
		if normalCalls != folders+2 || len(ordinary) != tracks {
			t.Fatal("ordinary scan did not cover the fixture")
		}
		if mode == "directory" {
			return
		}
	} else {
		for _, row := range tree {
			if row.Folder == 0 {
				ordinary[row.Path] = strconv.Itoa(row.ID)
			}
		}
	}
	pager, ok := h.drv.(baiduTreePager)
	if !ok {
		t.Fatal("production Baidu driver does not have the selected-tree pager")
	}
	collected := make(map[string]string)
	started := time.Now()
	anchor, _, _, err := normal.ListScanPage(t.Context(), root, 0)
	if err != nil || len(anchor) != 1000 || !anchor[0].IsDir() {
		t.Fatalf("ordinary witness page failed: %v", err)
	}
	var first time.Duration
	for cursor := uint64(0); ; {
		rows, next, err := pager.ListTreePage(t.Context(), root, cursor)
		if err != nil {
			t.Fatal(err)
		}
		for _, row := range rows {
			if !row.IsDir() {
				if first == 0 {
					first = time.Since(started)
				}
				collected[row.GetPath()] = row.GetID()
			}
		}
		if next == 0 {
			break
		}
		cursor = next
	}
	t.Logf("recursive transport: %d records, %d requests + 1 witness, delay=%s, first batch=%s, elapsed=%s",
		len(collected), recursiveCalls, delay, first, time.Since(started))
	if len(ordinary) != tracks || !reflect.DeepEqual(collected, ordinary) ||
		recursiveCalls != 22 || cursors[0] != 0 || cursors[1] != key(1000) {
		t.Fatal("recursive and ordinary directory listings differ")
	}
}
