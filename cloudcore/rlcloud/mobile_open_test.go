package main

import (
	"encoding/json"
	"encoding/xml"
	"fmt"
	"net/http"
	"strconv"
	"strings"
	"testing"
	"time"

	"github.com/OpenListTeam/OpenList/v4/internal/model"
)

const mobileTestConfig = `{"app_id":"fixture-app","app_secret":"fixture-secret","channel_id":"fixture-channel","device_id":"fixture-device","access_token":"fixture-initial","use_online_api":true,"api_url_address":"https://unapproved.invalid"}`

func TestMobileOpenOfficialContracts(t *testing.T) {
	const mediaAddress = "https://download.invalid/file?representation=original&amp;fixture=1"
	for _, scenario := range []string{"normal", "rotate", "early-renewal", "early-renewal-unavailable", "denied", "insecure-cdn", "repeated-page"} {
		t.Run(scenario, func(t *testing.T) {
			network, renewals, cdnReads := 0, 0, 0
			pages := map[int]int{}
			installProviderTransport(t, transportFunc(func(req *http.Request) (*http.Response, error) {
				network++
				key := req.Method + " " + req.URL.Host + req.URL.Path
				xmlReply := func(value string) (*http.Response, error) { return providerResponse(req, 200, "text/xml", value), nil }
				switch key {
				case "POST miniapp.yun.139.com/open-mpplatform/oauth2/refreshToken":
					renewals++
					var input map[string]string
					if err := json.NewDecoder(req.Body).Decode(&input); err != nil || len(input) != 3 || input["appId"] != "fixture-app" || input["appSecret"] != "fixture-secret" || input["refreshToken"] != "fixture-initial" {
						t.Error("refresh contract mismatch")
					}
					if scenario == "denied" || scenario == "early-renewal-unavailable" {
						return providerResponse(req, 200, "application/json", `{"code":401,"message":"invalid grant"}`), nil
					}
					return providerResponse(req, 200, "application/json", `{"code":0,"data":{"accesstoken":"fixture-rotated","expiresIn":720}}`), nil
				case "POST miniapp.yun.139.com/richlifeApp/devapp/getdisk", "POST miniapp.yun.139.com/richlifeApp/devapp/downloadRequest":
					wanted := "fixture-initial"
					if renewals > 0 && scenario != "early-renewal-unavailable" {
						wanted = "fixture-rotated"
					}
					for name, value := range map[string]string{"appid": "fixture-app", "secretkey": "fixture-secret", "accesstoken": wanted, "channelid": "fixture-channel", "deviceid": "fixture-device"} {
						if req.Header.Get(name) != value {
							t.Errorf("wrong header %s", name)
						}
					}
					if !strings.HasPrefix(req.Header.Get("Content-Type"), "text/xml") {
						t.Error("missing XML content type")
					}
					if (scenario == "rotate" || scenario == "denied") && renewals == 0 {
						return xmlReply(`<result resultCode="200000404"/>`)
					}
					if strings.HasSuffix(key, "getdisk") {
						var in mobileListRequest
						if err := xml.NewDecoder(req.Body).Decode(&in); err != nil || in.CatalogID != "root" || in.EndNumber != in.StartNumber+99 || in.FilterType != 0 {
							t.Error("root/pagination request differs from official contract")
						}
						pages[in.StartNumber]++
						var entries strings.Builder
						if in.StartNumber == 1 || scenario == "repeated-page" {
							entries.WriteString(`<catalogList length="100">`)
							for i := 1; i <= 100; i++ {
								fmt.Fprintf(&entries, `<catalogInfo><catalogID>folder-%d</catalogID><catalogName>Folder %d</catalogName></catalogInfo>`, i, i)
							}
							entries.WriteString(`</catalogList>`)
						} else {
							entries.WriteString(`<contentList length="1"><contentInfo><contentID>fixture-file-42</contentID><contentName>曲目.wav</contentName><contentSize>4</contentSize><updateTime>20261127120000</updateTime><digest>abcd</digest><owner>12300000000</owner></contentInfo></contentList>`)
						}
						return xmlReply(`<result resultCode="0"><getDiskResult><nodeCount>101</nodeCount>` + entries.String() + `</getDiskResult></result>`)
					}
					var in mobileDownloadRequest
					if err := xml.NewDecoder(req.Body).Decode(&in); err != nil || in.ContentID != "fixture-file-42" || in.Owner != "12300000000" || in.ShareCatalog != "" {
						t.Error("official single-file download contract mismatch")
					}
					address := mediaAddress
					if scenario == "insecure-cdn" {
						address = strings.Replace(mediaAddress, "https:", "http:", 1)
					}
					return xmlReply(`<result resultCode="0"><String>` + address + `</String></result>`)
				case "GET download.invalid/file":
					cdnReads++
					for _, header := range []string{"appid", "secretkey", "accesstoken", "channelid", "deviceid", "Authorization", "Cookie"} {
						if req.Header.Get(header) != "" {
							t.Errorf("authorization leaked to CDN: %s", header)
						}
					}
					if req.URL.Query().Get("representation") != "original" || req.URL.Query().Get("fixture") != "1" {
						t.Error("signed URL XML was decoded incorrectly")
					}
					body, span := "W", "bytes 0-0/4"
					if req.Header.Get("Range") == "bytes=1-2" {
						body, span = "AV", "bytes 1-2/4"
					} else if req.Header.Get("Range") != "bytes=0-0" {
						t.Error("unexpected range")
					}
					reply := providerResponse(req, 206, "audio/wav", body)
					reply.Header.Set("Content-Range", span)
					return reply, nil
				default:
					return nil, fmt.Errorf("unapproved endpoint: %s", key)
				}
			}))
			cfg := initConfig{Driver: "139CloudOpen", MountID: "test-storage", Addition: json.RawMessage(mobileTestConfig)}
			if strings.HasPrefix(scenario, "early-renewal") {
				expires := strconv.FormatInt(time.Now().Add(2*time.Hour).UnixMilli(), 10)
				cfg.Addition = json.RawMessage(strings.TrimSuffix(mobileTestConfig, "}") + `,"expires_at":"` + expires + `"}`)
			}
			invalid := cfg
			invalid.Addition = json.RawMessage(strings.Replace(mobileTestConfig, `"device_id":"fixture-device",`, "", 1))
			if _, code := openStorage(invalid); code != -5 || network != 0 {
				t.Fatalf("missing device was not rejected before traffic: %d, %d", code, network)
			}
			h, code := openStorage(cfg)
			if code != 0 {
				t.Fatalf("init: %d", code)
			}
			defer h.release()
			root, err := h.rootObject(t.Context())
			if err != nil || root.GetID() != "root" {
				t.Fatal("default root differs")
			}
			rows, err := h.drv.List(t.Context(), root, model.ListArgs{})
			if scenario == "denied" || scenario == "repeated-page" {
				if err == nil || cdnReads != 0 || (scenario == "denied" && renewals != 1) {
					t.Fatalf("bad listing was accepted: err=%v retries=%d", err, renewals)
				}
				return
			}
			if err != nil || len(rows) != 101 || !rows[0].IsDir() || rows[100].GetID() != "fixture-file-42" || pages[1] != 1 || pages[101] != 1 {
				t.Fatalf("root listing or page mismatch: count=%d err=%v pages=%v", len(rows), err, pages)
			}
			if scenario == "rotate" || scenario == "early-renewal" {
				snapshot, err := h.rotatedTokens()
				if err != nil || renewals != 1 || len(snapshot) != 2 || snapshot["access_token"] != "fixture-rotated" || snapshot["expires_at"] == "" {
					t.Fatalf("rotation snapshot fields or exchange count mismatch: %v", err)
				}
			}
			ok, err := h.supportsRange(t.Context(), "曲目.wav")
			if scenario == "insecure-cdn" {
				if err == nil || ok || cdnReads != 0 {
					t.Fatal("insecure URL reached media transport")
				}
				return
			}
			if err != nil || !ok {
				t.Fatalf("range preflight: %t, %v", ok, err)
			}
			ln, size, err := h.fileLink(t.Context(), "曲目.wav")
			if err != nil || size != 4 {
				t.Fatalf("download link: %d %v", size, err)
			}
			defer ln.Close()
			r := rangeFile{link: ln, size: size}
			data := make([]byte, 2)
			if err = r.read(t.Context(), 1, data); err != nil || string(data) != "AV" || cdnReads != 2 {
				t.Fatalf("seek bytes or count wrong: %q %v", data, err)
			}
			if scenario == "early-renewal-unavailable" && renewals != 1 {
				t.Fatalf("temporary renewal error was retried prematurely: %d", renewals)
			}
			t.Logf("139CloudOpen production factory, authenticated root/list paging, official signed URL, two exact Range reads, token exchanges=%d", renewals)
		})
	}
}
