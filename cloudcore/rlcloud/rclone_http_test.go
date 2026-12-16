package main

import (
	"bufio"
	"context"
	"crypto/ed25519"
	"crypto/rand"
	"crypto/tls"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/json"
	"encoding/pem"
	"fmt"
	"io"
	"math/big"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	rc "github.com/rclone/rclone/fs"
	"github.com/rclone/rclone/fs/fshttp"
)

// The TLS proxy only serves in-memory fixtures. CONNECT never dials its target.
func rcloneFixtureProxy(t *testing.T, serve http.Handler) (string, string) {
	t.Helper()
	pub, key, err := ed25519.GenerateKey(rand.Reader)
	if err != nil {
		t.Fatal(err)
	}
	now := time.Now()
	cert := &x509.Certificate{
		SerialNumber: big.NewInt(1), Subject: pkix.Name{CommonName: "RLPlayer only test CA"},
		DNSNames:  []string{"www.googleapis.com", "oauth2.googleapis.com", "graph.microsoft.com", "login.microsoftonline.com", "rlplayer-test-cdn.example"},
		NotBefore: now.Add(-time.Minute), NotAfter: now.Add(time.Hour),
		BasicConstraintsValid: true, IsCA: true, KeyUsage: x509.KeyUsageCertSign | x509.KeyUsageDigitalSignature,
		ExtKeyUsage: []x509.ExtKeyUsage{x509.ExtKeyUsageServerAuth},
	}
	der, err := x509.CreateCertificate(rand.Reader, cert, cert, pub, key)
	if err != nil {
		t.Fatal(err)
	}
	file := filepath.Join(t.TempDir(), "fixture.pem")
	if err := os.WriteFile(file, pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: der}), 0o600); err != nil {
		t.Fatal(err)
	}
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, connect *http.Request) {
		if connect.Method != http.MethodConnect {
			http.Error(w, "fixture supports only CONNECT", http.StatusBadRequest)
			return
		}
		conn, _, err := w.(http.Hijacker).Hijack()
		if err != nil {
			return
		}
		defer conn.Close()
		_ = conn.SetDeadline(time.Now().Add(10 * time.Second))
		io.WriteString(conn, "HTTP/1.1 200 Connection established\r\n\r\n")
		peer := tls.Server(conn, &tls.Config{Certificates: []tls.Certificate{{Certificate: [][]byte{der}, PrivateKey: key}}})
		req, err := http.ReadRequest(bufio.NewReader(peer))
		if err != nil {
			return
		}
		defer req.Body.Close()
		reply := httptest.NewRecorder()
		serve.ServeHTTP(reply, req)
		response := reply.Result()
		defer response.Body.Close()
		response.Close = true
		_ = response.Write(peer)
	}))
	t.Cleanup(server.Close)
	return server.URL, file
}

func TestRcloneBackendsOfficialHTTP(t *testing.T) {
	const sample = "raw rclone media fixture"
	for _, tc := range []struct{ name, backend, host string }{
		{rcloneGoogleName, "drive", "www.googleapis.com"},
		{rcloneOneDriveName, "onedrive", "graph.microsoft.com"},
	} {
		t.Run(tc.backend, func(t *testing.T) {
			// This test's cloned rclone context sends every connection to its
			// loopback-only proxy. The normal ABI never receives such a context.
			t.Setenv("RTA_NET_TESTS", "1")
			requests := make(chan string, 64)
			proxy, ca := rcloneFixtureProxy(t, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
				requests <- r.Method + " " + r.Host + r.URL.Path + " " + r.Header.Get("Range")
				w.Header().Set("Content-Type", "application/json")
				if r.Method == http.MethodPost && (r.Host == "oauth2.googleapis.com" || r.Host == "login.microsoftonline.com") {
					if r.ParseForm() != nil || r.Form.Get("grant_type") != "refresh_token" || r.Form.Get("refresh_token") != "rlp-fixture-refresh" {
						http.Error(w, "Unexpected simulated refresh", http.StatusBadRequest)
						return
					}
					io.WriteString(w, `{"access_token":"rlp-fixture-token","token_type":"Bearer","refresh_token":"rlp-fixture-rotated","expires_in":3600}`)
					return
				}
				if r.Host == "rlplayer-test-cdn.example" && r.Header.Get("Authorization") != "" {
					http.Error(w, "Unexpected credentials on the CDN", http.StatusBadRequest)
					return
				}
				if r.Host != "rlplayer-test-cdn.example" && (r.Host != tc.host || r.Method != http.MethodGet || r.Header.Get("Authorization") != "Bearer rlp-fixture-token") {
					http.Error(w, "Unexpected simulated service request", http.StatusBadRequest)
					return
				}
				if r.Host == "graph.microsoft.com" && strings.HasSuffix(r.URL.Path, "/content") {
					http.Redirect(w, r, "https://rlplayer-test-cdn.example/content", http.StatusFound)
					return
				}
				if r.URL.Query().Get("alt") == "media" || r.Host == "rlplayer-test-cdn.example" {
					if r.Header.Get("Range") == "bytes=4-8" {
						w.Header().Set("Content-Range", fmt.Sprintf("bytes 4-8/%d", len(sample)))
						w.WriteHeader(http.StatusPartialContent)
						io.WriteString(w, sample[4:9])
					} else {
						io.WriteString(w, sample)
					}
					return
				}
				if tc.backend == "drive" {
					item := fmt.Sprintf(`{"id":"media-id","name":"fixture.wav","mimeType":"audio/wav","size":"%d","md5Checksum":"b6d81b360a5672d80c27430f39153e2c","modifiedTime":"2025-01-01T00:00:00Z"}`, len(sample))
					if strings.HasSuffix(r.URL.Path, "/files/root") {
						io.WriteString(w, `{"id":"root-id","name":"root","mimeType":"application/vnd.google-apps.folder"}`)
					} else if strings.HasSuffix(r.URL.Path, "/files") {
						io.WriteString(w, `{"files":[`+item+`]}`)
					} else if strings.HasSuffix(r.URL.Path, "/files/media-id") {
						io.WriteString(w, item)
					} else if strings.HasSuffix(r.URL.Path, "/about") {
						io.WriteString(w, `{"exportFormats":{},"importFormats":{}}`)
					} else {
						http.Error(w, "Unknown Google fixture path", http.StatusNotFound)
					}
					return
				}
				item := fmt.Sprintf(`{"id":"media-id","name":"fixture.wav","size":%d,"file":{"mimeType":"audio/wav"},"lastModifiedDateTime":"2025-01-01T00:00:00Z","parentReference":{"driveId":"fixture-drive"}}`, len(sample))
				if strings.HasSuffix(r.URL.Path, "/children") {
					io.WriteString(w, `{"value":[`+item+`]}`)
				} else if strings.HasSuffix(r.URL.Path, "/root") {
					io.WriteString(w, `{"id":"root-id","name":"root","folder":{"childCount":1},"parentReference":{"driveId":"fixture-drive"}}`)
				} else if strings.HasSuffix(r.URL.Path, "/media-id") {
					io.WriteString(w, item)
				} else {
					http.Error(w, "Unknown OneDrive fixture path", http.StatusNotFound)
				}
			}))
			fshttp.ResetTransport()
			defer fshttp.ResetTransport()
			ctx, config := rc.AddConfig(context.Background())
			config.HTTPProxy, config.CaCert = proxy, []string{ca}
			config.Timeout = rc.Duration(2 * time.Second)
			config.ConnectTimeout = rc.Duration(2 * time.Second)
			d := &rcloneRead{name: tc.name, backend: tc.backend}
			rawToken, _ := json.Marshal(map[string]any{
				"access_token": "expired-fixture-token", "refresh_token": "rlp-fixture-refresh",
				"token_type": "Bearer", "expiry": time.Now().Add(-time.Hour),
			})
			d.addition.Token, d.addition.DriveID, d.addition.DriveType = string(rawToken), "fixture-drive", "personal"
			if err := d.Init(ctx); err != nil {
				t.Fatalf("real rclone mount: %v; requests=%v", err, requestedRclonePaths(requests))
			}
			defer d.Drop(ctx)
			h := storageHandle{drv: d, inputTokens: map[string]string{"token": string(rawToken)}}
			link, size, err := h.fileLink(ctx, "fixture.wav")
			if err != nil {
				t.Fatalf("real rclone directory lookup: %v; requests=%v", err, requestedRclonePaths(requests))
			}
			defer link.Close()
			if size != int64(len(sample)) {
				t.Fatalf("file size = %d", size)
			}
			reader := rangeFile{link: link, size: size}
			out := make([]byte, 5)
			if err := reader.read(ctx, 4, out); err != nil || string(out) != sample[4:9] {
				t.Fatalf("real rclone Range: %v; requests=%v", err, requestedRclonePaths(requests))
			}
			whole := make([]byte, size)
			if err := reader.read(ctx, 0, whole); err != nil || string(whole) != sample {
				t.Fatalf("real rclone original bytes: %v; requests=%v", err, requestedRclonePaths(requests))
			}
			snapshot, err := h.rotatedTokens()
			if err != nil || len(snapshot) != 1 || !strings.Contains(snapshot["token"], "rlp-fixture-rotated") ||
				strings.Contains(snapshot["token"], "expired-fixture-token") {
				t.Fatal("rclone refresh did not hand the rotated token to the host snapshot")
			}
		})
	}
}

func requestedRclonePaths(requests chan string) []string {
	result := []string{}
	for len(requests) > 0 {
		result = append(result, <-requests)
	}
	return result
}
