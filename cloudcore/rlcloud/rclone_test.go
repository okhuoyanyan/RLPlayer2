package main

import (
	"bytes"
	"context"
	"encoding/json"
	"io"
	"net/http"
	"net/url"
	"reflect"
	"strings"
	"testing"

	"github.com/OpenListTeam/OpenList/v4/internal/model"
	"github.com/OpenListTeam/OpenList/v4/internal/op"
	"github.com/OpenListTeam/OpenList/v4/pkg/http_range"
	rc "github.com/rclone/rclone/fs"
)

func TestRcloneOfficialOptions(t *testing.T) {
	for _, tc := range []struct {
		provider, host string
		scopes         []string
	}{
		{"google", "accounts.google.com", []string{"https://www.googleapis.com/auth/drive.readonly"}},
		{"onedrive", "login.microsoftonline.com", []string{"Files.Read", "offline_access"}},
	} {
		t.Run(tc.provider, func(t *testing.T) {
			opts, _, err := rcloneOAuthConfig(context.Background(), tc.provider)
			if err != nil {
				t.Fatal(err)
			}
			conf := opts.OAuth2Config.MakeOauth2Config()
			loopback, err := rcloneOAuthEndpoints(tc.provider, conf)
			if err != nil || loopback == nil || conf.ClientID == "" {
				t.Fatal("upstream provider layout or default identity missing")
			}
			auth, err := url.Parse(conf.AuthCodeURL("fixture-state"))
			if err != nil || auth.Host != tc.host || !reflect.DeepEqual(strings.Fields(auth.Query().Get("scope")), tc.scopes) {
				t.Fatal("provider URL or read-only scope differs")
			}
		})
	}
}

func TestRcloneCallbackState(t *testing.T) {
	started, err := startRcloneOAuth("onedrive")
	if err != nil {
		t.Fatal(err)
	}
	id := started["authId"].(string)
	t.Cleanup(func() {
		rcloneOAuth.Lock()
		if session := rcloneOAuth.sessions[id]; session != nil {
			delete(rcloneOAuth.sessions, id)
			session.cancel()
		}
		rcloneOAuth.Unlock()
	})
	auth, err := url.Parse(started["authorizeUrl"].(string))
	if err != nil {
		t.Fatal(err)
	}
	redirect, err := url.Parse(auth.Query().Get("redirect_uri"))
	if err != nil || auth.Query().Get("code_challenge_method") != "S256" {
		t.Fatal("missing proof-key challenge")
	}
	client := &http.Client{Transport: &http.Transport{}}
	defer client.CloseIdleConnections()
	for _, tc := range []struct {
		state string
		code  int
	}{
		{"incorrect", http.StatusBadRequest},
		{auth.Query().Get("state"), http.StatusForbidden},
	} {
		redirect.RawQuery = url.Values{"state": {tc.state}, "error": {"access_denied"}}.Encode()
		resp, err := client.Get(redirect.String())
		if err != nil {
			t.Fatal("local callback unavailable")
		}
		resp.Body.Close()
		if resp.StatusCode != tc.code {
			t.Fatalf("callback status = %d, want %d", resp.StatusCode, tc.code)
		}
	}
	rcloneOAuth.Lock()
	session := rcloneOAuth.sessions[id]
	rcloneOAuth.Unlock()
	if session == nil || session.status != "error" || len(session.addition) != 0 {
		t.Fatal("a denied callback must not produce account credentials")
	}
}

type sampleRcloneFile struct {
	rc.Object
	content   []byte
	ignore    bool
	requested []*rc.RangeOption
}

func (f *sampleRcloneFile) Size() int64 { return int64(len(f.content)) }
func (f *sampleRcloneFile) Open(_ context.Context, options ...rc.OpenOption) (io.ReadCloser, error) {
	data := f.content
	if len(options) != 0 {
		span := options[0].(*rc.RangeOption)
		f.requested = append(f.requested, span)
		if !f.ignore {
			data = data[span.Start : span.End+1]
		}
	}
	return io.NopCloser(bytes.NewReader(data)), nil
}

func TestRcloneReadBridge(t *testing.T) {
	ctx := context.Background()
	d := &rcloneRead{name: rcloneOneDriveName, backend: "onedrive"}
	file := &sampleRcloneFile{content: []byte("rclone raw music bytes")}
	obj := &rcloneFile{file: file}
	obj.Size = file.Size()
	link, err := d.Link(ctx, obj, model.LinkArgs{})
	if err != nil {
		t.Fatal(err)
	}
	raw := rangeFile{link: link, size: file.Size()}
	out := make([]byte, 5)
	if err := raw.read(ctx, 7, out); err != nil || string(out) != "raw m" || file.requested[0].Start != 7 {
		t.Fatal("rclone bridge did not request or preserve the range")
	}
	file.ignore = true
	if err := raw.read(ctx, 7, out); err != errNoRange {
		t.Fatal("reader accepted a whole body for a partial request")
	}
	full, err := link.RangeReader.RangeRead(ctx, http_range.Range{Length: file.Size()})
	if err != nil {
		t.Fatal(err)
	}
	got, err := io.ReadAll(full)
	full.Close()
	if err != nil || !bytes.Equal(got, file.content) {
		t.Fatal("whole-object cache input differs")
	}
}

func TestRcloneMountSnapshot(t *testing.T) {
	ctor, err := op.GetDriver(rcloneOneDriveName)
	if err != nil {
		t.Fatal(err)
	}
	d := ctor().(*rcloneRead)
	cfg := initConfig{Driver: rcloneOneDriveName, MountID: "example", Addition: json.RawMessage(
		`{"token":"private-initial","drive_id":"test-drive","drive_type":"personal","client_secret":"must-not-be-used"}`)}
	data, err := driverConfig(d, cfg)
	if err != nil || data["client_secret"] != "" {
		t.Fatal("allowlist did not accept only private token and drive identity")
	}
	_, settings, err := rcloneOptions("onedrive")
	if err != nil {
		t.Fatal(err)
	}
	settings.Set("token", "private-rotated")
	d.settings = settings
	h := storageHandle{drv: d, inputTokens: data}
	changed, err := h.rotatedTokens()
	if err != nil || !reflect.DeepEqual(changed, map[string]string{"token": "private-rotated"}) {
		t.Fatal("only the rotated token should reach the host snapshot")
	}
}
