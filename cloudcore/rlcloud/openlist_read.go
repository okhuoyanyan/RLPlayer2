// SPDX-License-Identifier: GPL-3.0-or-later
package main

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"net/netip"
	"net/url"
	"path"
	"strings"
	"time"

	"github.com/OpenListTeam/OpenList/v4/internal/driver"
	"github.com/OpenListTeam/OpenList/v4/internal/errs"
	"github.com/OpenListTeam/OpenList/v4/internal/loopbackhttp"
	"github.com/OpenListTeam/OpenList/v4/internal/model"
	"github.com/OpenListTeam/OpenList/v4/internal/op"
	"github.com/OpenListTeam/OpenList/v4/pkg/utils"
)

const openListReadName = "OpenListReadOnly"
const openListPageSize = 200

type openListAddition struct {
	driver.RootPath
	Address      string `json:"url"`
	Vendor       string `json:"vendor"`
	Username     string `json:"username"`
	Password     string `json:"password"`
	OTPCode      string `json:"otp_code"`
	Token        string `json:"token"`
	MetaPassword string `json:"meta_password"`
}

type openListRead struct {
	model.Storage
	addition openListAddition
	endpoint *url.URL
	client   *http.Client
}

func init() {
	op.RegisterDriver(func() driver.Driver { return &openListRead{} })
}

func (d *openListRead) Config() driver.Config {
	return driver.Config{Name: openListReadName, DefaultRoot: "/"}
}
func (d *openListRead) GetAddition() driver.Additional { return &d.addition }
func (d *openListRead) GetRootPath() string            { return d.addition.RootPath.GetRootPath() }
func (d *openListRead) Drop(context.Context) error     { return nil }

func openListLoopback(host string) bool {
	if strings.EqualFold(host, "localhost") {
		return true
	}
	ip, err := netip.ParseAddr(host)
	return err == nil && ip.Unmap().IsLoopback()
}

func (d *openListRead) validate() error {
	a := &d.addition
	switch a.Vendor {
	case "baidu", "xunlei", "quark", "aliyun", "115", "123", "189", "139", "onedrive", "google":
	default:
		return errors.New("不支持的 OpenList 网盘厂商")
	}
	u, err := url.Parse(strings.TrimSpace(a.Address))
	if err != nil || u.Hostname() == "" || u.User != nil || u.ForceQuery || u.RawQuery != "" || u.Fragment != "" ||
		strings.ContainsAny(u.Path, "\\\x00\r\n") {
		return errors.New("OpenList 实例地址无效")
	}
	if u.Scheme != "https" && (u.Scheme != "http" || !openListLoopback(u.Hostname())) {
		return errors.New("OpenList 实例需使用 HTTPS，本机实例可用 HTTP")
	}
	u.Host = strings.ToLower(u.Host)
	if (u.Scheme == "https" && u.Port() == "443") || (u.Scheme == "http" && u.Port() == "80") {
		u.Host = strings.TrimSuffix(u.Host, ":"+u.Port())
	}
	u.Path, u.RawPath = strings.TrimRight(u.Path, "/"), ""
	if u.Path != "" && (path.Clean(u.Path) != u.Path || strings.HasPrefix(u.Path, "//")) {
		return errors.New("OpenList 实例地址路径无效")
	}
	root := d.GetRootPath()
	if err := validateOpenListPath(root); err != nil {
		return err
	}
	a.RootFolderPath = path.Clean(root)
	a.Address, d.endpoint = u.String(), u
	if a.Password != "" && (strings.TrimSpace(a.Username) == "" || a.Token != "") ||
		a.OTPCode != "" && a.Password == "" || a.Username != "" && a.Password == "" && a.Token == "" ||
		strings.ContainsAny(a.Token, "\x00\r\n") {
		return errors.New("OpenList 登录参数无效")
	}
	return nil
}

func validateOpenListPath(p string) error {
	if !strings.HasPrefix(p, "/") || strings.HasPrefix(p, "//") || strings.ContainsAny(p, "\\\x00\r\n") {
		return errors.New("OpenList 挂载路径无效")
	}
	for segment := range strings.SplitSeq(p, "/") {
		if segment == "." || segment == ".." {
			return errors.New("OpenList 挂载路径无效")
		}
	}
	return nil
}

func (d *openListRead) Init(ctx context.Context) error {
	if err := d.validate(); err != nil {
		return err
	}
	a := &d.addition
	if a.Password != "" {
		var result struct {
			Token string `json:"token"`
		}
		err := d.request(ctx, "/auth/login", map[string]string{
			"username": a.Username, "password": a.Password, "otp_code": a.OTPCode,
		}, &result)
		a.Password, a.OTPCode = "", ""
		if err != nil {
			return err
		}
		if strings.TrimSpace(result.Token) == "" || strings.ContainsAny(result.Token, "\x00\r\n") {
			return errors.New("OpenList 登录未返回有效凭据")
		}
		a.Token = result.Token
	}
	_, err := d.listPage(ctx, d.GetRootPath(), 1, 1)
	return err
}

var openListAPI = &http.Client{
	Transport: loopbackhttp.Transport(nil),
	CheckRedirect: func(*http.Request, []*http.Request) error {
		return http.ErrUseLastResponse
	},
}

var errOpenListReauth = errors.New("OpenList 登录已失效，请重新登录")

func (d *openListRead) request(ctx context.Context, endpoint string, input any, result any) error {
	body, err := json.Marshal(input)
	if err != nil {
		return err
	}
	req, err := http.NewRequestWithContext(ctx, http.MethodPost, d.addition.Address+"/api"+endpoint, bytes.NewReader(body))
	if err != nil {
		return errors.New("OpenList 请求地址无效")
	}
	req.Header.Set("Content-Type", "application/json")
	if d.addition.Token != "" {
		req.Header.Set("Authorization", d.addition.Token)
	}
	client := d.client
	if client == nil {
		client = openListAPI
	}
	resp, err := client.Do(req)
	if err != nil {
		return fmt.Errorf("无法连接 OpenList 实例: %w", errs.CloudNetwork)
	}
	defer resp.Body.Close()
	if resp.StatusCode == http.StatusUnauthorized && d.addition.Token != "" {
		return errOpenListReauth
	}
	if resp.StatusCode == http.StatusTooManyRequests {
		return errs.CloudRateLimit
	}
	if resp.StatusCode != http.StatusOK {
		return fmt.Errorf("OpenList 请求失败（HTTP %d）", resp.StatusCode)
	}
	envelope := struct {
		Code int `json:"code"`
		Data any `json:"data"`
	}{Data: result}
	dec := json.NewDecoder(io.LimitReader(resp.Body, 8<<20))
	if err = dec.Decode(&envelope); err != nil {
		return errors.New("OpenList 返回的文件接口数据无效")
	}
	if envelope.Code == http.StatusUnauthorized && d.addition.Token != "" {
		return errOpenListReauth
	}
	if envelope.Code == http.StatusTooManyRequests {
		return errs.CloudRateLimit
	}
	if envelope.Code != 200 {
		return fmt.Errorf("OpenList 请求失败（状态 %d）", envelope.Code)
	}
	if envelope.Data == nil {
		return errors.New("OpenList 未返回请求的数据")
	}
	return nil
}

type openListObject struct {
	Name     string    `json:"name"`
	Size     int64     `json:"size"`
	IsDir    bool      `json:"is_dir"`
	Modified time.Time `json:"modified"`
	Created  time.Time `json:"created"`
	HashInfo string    `json:"hashinfo"`
	RawURL   string    `json:"raw_url"`
}

type openListEntry struct {
	model.Object
	rawURL string
}

func (o openListObject) entry(fullPath string) *openListEntry {
	return &openListEntry{Object: model.Object{
		Name: o.Name, ID: fullPath, Path: fullPath, Size: o.Size, IsFolder: o.IsDir,
		Modified: o.Modified, Ctime: o.Created, HashInfo: utils.FromString(o.HashInfo),
	}, rawURL: o.RawURL}
}

type openListPage struct {
	Content []openListObject `json:"content"`
	Total   int              `json:"total"`
}

func (d *openListRead) listPage(ctx context.Context, p string, page, perPage int) (openListPage, error) {
	result := openListPage{Total: -1}
	err := d.request(ctx, "/fs/list", map[string]any{
		"path": p, "password": d.addition.MetaPassword, "page": page, "per_page": perPage,
	}, &result)
	expected := min(perPage, max(0, result.Total-(page-1)*perPage))
	if err == nil && (result.Total < 0 || len(result.Content) != expected) {
		err = errors.New("OpenList 返回的目录分页无效")
	}
	return result, err
}

func (d *openListRead) containsPath(p string) bool {
	root := d.GetRootPath()
	return p == root || strings.HasPrefix(p, strings.TrimSuffix(root, "/")+"/")
}

func (d *openListRead) ListScanPage(ctx context.Context, directory string, offset int) ([]model.Obj, int, int, error) {
	if validateOpenListPath(directory) != nil || !d.containsPath(directory) || offset%openListPageSize != 0 {
		return nil, 0, -1, errors.New("OpenList 目录或分页超出挂载范围")
	}
	result, err := d.listPage(ctx, directory, offset/openListPageSize+1, openListPageSize)
	if err != nil {
		return nil, 0, -1, err
	}
	items := make([]model.Obj, 0, len(result.Content))
	for _, obj := range result.Content {
		if obj.Name == "" || obj.Name == "." || obj.Name == ".." || strings.ContainsAny(obj.Name, "/\\\x00\r\n") {
			return nil, 0, -1, errors.New("OpenList 返回了无效的文件名")
		}
		items = append(items, obj.entry(path.Join(directory, obj.Name)))
	}
	next := offset + len(result.Content)
	if next >= result.Total {
		next = 0
	}
	return items, next, result.Total, nil
}

func (d *openListRead) List(ctx context.Context, dir model.Obj, _ model.ListArgs) ([]model.Obj, error) {
	p := dir.GetPath()
	if validateOpenListPath(p) != nil || !d.containsPath(p) {
		return nil, errors.New("OpenList 目录超出挂载范围")
	}
	items := make([]model.Obj, 0)
	seen := make(map[string]bool)
	total := -1
	for page := 1; ; page++ {
		if err := ctx.Err(); err != nil {
			return nil, err
		}
		result, err := d.listPage(ctx, p, page, openListPageSize)
		if err != nil {
			return nil, err
		}
		if total >= 0 && result.Total != total {
			return nil, errors.New("OpenList 目录在分页期间发生变化")
		}
		total = result.Total
		for _, obj := range result.Content {
			if obj.Name == "" || obj.Name == "." || obj.Name == ".." || strings.ContainsAny(obj.Name, "/\\\x00\r\n") {
				continue
			}
			if seen[obj.Name] {
				return nil, errors.New("OpenList 目录在分页期间发生变化")
			}
			seen[obj.Name] = true
			items = append(items, obj.entry(path.Join(p, obj.Name)))
		}
		if (page-1)*openListPageSize+len(result.Content) >= result.Total {
			return items, nil
		}
	}
}

func (d *openListRead) Get(ctx context.Context, rel string) (model.Obj, error) {
	if err := validateOpenListPath(rel); err != nil {
		return nil, err
	}
	p := path.Join(d.GetRootPath(), rel)
	var obj openListObject
	if err := d.request(ctx, "/fs/get", map[string]string{
		"path": p, "password": d.addition.MetaPassword,
	}, &obj); err != nil {
		return nil, err
	}
	if p != "/" && obj.Name != path.Base(p) {
		return nil, errors.New("OpenList 返回的文件与请求路径不符")
	}
	return obj.entry(p), nil
}

func (d *openListRead) Link(ctx context.Context, file model.Obj, _ model.LinkArgs) (*model.Link, error) {
	p := file.GetPath()
	if validateOpenListPath(p) != nil || !d.containsPath(p) || file.IsDir() {
		return nil, errors.New("OpenList 文件超出挂载范围或不可读取")
	}
	entry, ok := file.(*openListEntry)
	if !ok || entry.rawURL == "" {
		obj, err := d.Get(ctx, "/"+strings.TrimPrefix(strings.TrimPrefix(p, d.GetRootPath()), "/"))
		if err != nil {
			return nil, err
		}
		entry = obj.(*openListEntry)
	}
	if entry.rawURL == "" {
		return nil, errors.New("OpenList 未提供文件下载地址")
	}
	base := *d.endpoint
	base.Path += "/"
	u, err := base.Parse(entry.rawURL)
	if err != nil || u.Hostname() == "" || u.User != nil || u.Fragment != "" ||
		(u.Scheme != "https" && !d.localDownload(u)) {
		return nil, errors.New("OpenList 提供的下载地址不安全")
	}
	// Signed download URLs carry their own authorization. Keep instance
	// credentials confined to the JSON API, even for same-origin downloads.
	return &model.Link{URL: u.String(), ContentLength: entry.Size}, nil
}

func (d *openListRead) localDownload(u *url.URL) bool {
	return u.Scheme == "http" && d.endpoint.Scheme == "http" &&
		strings.EqualFold(u.Host, d.endpoint.Host) && openListLoopback(u.Hostname())
}

var _ driver.Driver = (*openListRead)(nil)
