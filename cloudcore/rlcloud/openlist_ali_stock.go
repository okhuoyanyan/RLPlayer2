// SPDX-License-Identifier: GPL-3.0-or-later
package main

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"io"
	"net/http"
	"net/url"
	"regexp"
	"strconv"
	"sync"
	"time"

	"github.com/OpenListTeam/OpenList/v4/internal/driver"
	"github.com/OpenListTeam/OpenList/v4/internal/model"
	"github.com/OpenListTeam/OpenList/v4/internal/op"
	"github.com/google/uuid"
)

const aliStockName = "OpenListAliStock"
const aliDriver = "AliyundriveOpen"
const aliStockRenewURL = "https://api.oplist.org/alicloud/renewapi"

var aliRootID = regexp.MustCompile("^[A-Za-z0-9_-]{1,128}$")
var errAliStock = errors.New("原版 OpenList 阿里云盘挂载不可读取")
var errStockSession = errors.New("private OpenList login required")

type aliStockAddition struct {
	driver.RootID
	RefreshToken string `json:"refresh_token"`
	DriveType    string `json:"drive_type"`
}

type aliStock struct {
	model.Storage
	addition aliStockAddition
	runtime  *stockRuntime
	mountID  string
	state    *aliStockMount
	key      aliStockKey
	failed   bool
}

type aliStockMount struct {
	mu                                    sync.Mutex
	runtime                               stockRuntime
	client                                *http.Client
	root, space, previous, refresh        string
	mountPath, readerName, readerPassword string
	adminToken                            string
	storageID, userID                     uint
	reader                                *openListRead
	refs                                  int
}

type aliStockKey struct {
	mountID, address string
	pid              uint32
}

var aliStockMounts = struct {
	sync.Mutex
	active map[aliStockKey]*aliStockMount
}{active: map[aliStockKey]*aliStockMount{}}

func init() {
	op.RegisterDriver(func() driver.Driver { return &aliStock{} })
}

func (d *aliStock) Config() driver.Config {
	return driver.Config{Name: aliStockName, DefaultRoot: "root"}
}
func (d *aliStock) GetRootId() string   { return d.addition.RootID.GetRootId() }
func (d *aliStock) GetRootPath() string { return "/" }
func (d *aliStock) GetAddition() driver.Additional {
	if d.state == nil {
		return &d.addition
	}
	d.state.mu.Lock()
	defer d.state.mu.Unlock()
	addition := d.addition
	addition.RefreshToken = d.state.refresh
	return &addition
}

func (d *aliStock) Init(ctx context.Context) error {
	if d.runtime == nil || !openListStockToken(d.addition.RefreshToken) {
		return errAliStock
	}
	runtime := *d.runtime
	d.runtime = nil
	client, err := stockHTTP(runtime)
	if err != nil {
		return errAliStock
	}
	key := aliStockKey{d.mountID, runtime.URL, runtime.PID}
	d.key = key
	aliStockMounts.Lock()
	defer aliStockMounts.Unlock()
	if existing := aliStockMounts.active[key]; existing != nil {
		existing.mu.Lock()
		defer existing.mu.Unlock()
		if existing.root != d.GetRootId() || existing.space != d.addition.DriveType ||
			existing.runtime != runtime || (d.addition.RefreshToken != existing.refresh && d.addition.RefreshToken != existing.previous) {
			return errAliStock
		}
		existing.refs++
		d.state = existing
		return nil
	}
	suffix := uuid.NewString()
	state := &aliStockMount{
		runtime: runtime, client: client, root: d.GetRootId(), space: d.addition.DriveType,
		previous: d.addition.RefreshToken, refresh: d.addition.RefreshToken,
		mountPath: "/rlplayer-" + suffix, readerName: "rlreader-" + suffix,
		readerPassword: uuid.NewString() + uuid.NewString(), refs: 1,
	}
	if err := state.provision(ctx); err != nil {
		state.finish()
		if state.refresh == d.addition.RefreshToken {
			return errAliStock
		}
		// An inaccessible handle allows the host to save a rotated token for an
		// existing mount without marking a failed first-time import as connected.
		d.addition.RefreshToken, d.failed = state.refresh, true
		return nil
	}
	aliStockMounts.active[key], d.state = state, state
	return nil
}

func (d *aliStock) Drop(context.Context) error {
	if d.state == nil {
		return nil
	}
	aliStockMounts.Lock()
	defer aliStockMounts.Unlock()
	state := d.state
	state.mu.Lock()
	defer state.mu.Unlock()
	state.refs--
	if state.refs == 0 {
		delete(aliStockMounts.active, d.key)
		state.finish()
	}
	d.state = nil
	return nil
}

func (d *aliStock) List(ctx context.Context, dir model.Obj, args model.ListArgs) ([]model.Obj, error) {
	var rows []model.Obj
	err := d.read(ctx, func(reader *openListRead) error {
		var err error
		rows, err = reader.List(ctx, dir, args)
		return err
	})
	return rows, err
}

func (d *aliStock) Get(ctx context.Context, rel string) (model.Obj, error) {
	var item model.Obj
	err := d.read(ctx, func(reader *openListRead) error {
		var err error
		item, err = reader.Get(ctx, rel)
		return err
	})
	return item, err
}

func (d *aliStock) Link(ctx context.Context, item model.Obj, args model.LinkArgs) (*model.Link, error) {
	var link *model.Link
	err := d.read(ctx, func(reader *openListRead) error {
		var err error
		link, err = reader.Link(ctx, item, args)
		return err
	})
	if err != nil {
		return nil, err
	}
	u, err := url.Parse(link.URL)
	if err != nil || u.Scheme != "https" {
		return nil, errAliStock
	}
	return link, nil
}

func (d *aliStock) read(ctx context.Context, f func(*openListRead) error) error {
	state := d.state
	if state == nil || d.failed {
		return errAliStock
	}
	state.mu.Lock()
	defer state.mu.Unlock()
	defer state.snapshot()
	err := f(state.reader)
	if errors.Is(err, errOpenListReauth) {
		token, authErr := state.readerLogin(ctx)
		if authErr == nil {
			state.reader.addition.Token = token
			err = f(state.reader)
		}
	}
	if err != nil {
		return errAliStock
	}
	return nil
}

func (s *aliStockMount) call(ctx context.Context, method, endpoint, token string, payload, result any) error {
	var body []byte
	if payload != nil {
		var err error
		body, err = json.Marshal(payload)
		if err != nil {
			return errAliStock
		}
	}
	req, err := http.NewRequestWithContext(ctx, method, s.runtime.URL+endpoint, bytes.NewReader(body))
	if err != nil {
		return errAliStock
	}
	if token != "" {
		req.Header.Set("Authorization", token)
	}
	if payload != nil {
		req.Header.Set("Content-Type", "application/json")
	}
	response, err := s.client.Do(req)
	if err != nil {
		return errAliStock
	}
	defer response.Body.Close()
	if response.StatusCode == http.StatusUnauthorized {
		return errStockSession
	}
	if response.StatusCode != http.StatusOK {
		return errAliStock
	}
	var envelope struct {
		Code int             `json:"code"`
		Data json.RawMessage `json:"data"`
	}
	if json.NewDecoder(io.LimitReader(response.Body, 8<<20)).Decode(&envelope) != nil {
		return errAliStock
	}
	if envelope.Code == http.StatusUnauthorized {
		return errStockSession
	}
	// The stock create route returns the newly inserted ID even if driver init fails.
	if result != nil && len(envelope.Data) > 0 && json.Unmarshal(envelope.Data, result) != nil {
		return errAliStock
	}
	if envelope.Code != 200 {
		return errAliStock
	}
	return nil
}

func (s *aliStockMount) login(ctx context.Context, user, password string) (string, error) {
	var auth struct {
		Token string `json:"token"`
	}
	err := s.call(ctx, http.MethodPost, "/api/auth/login", "", map[string]string{"username": user, "password": password}, &auth)
	if err != nil || !openListStockToken(auth.Token) {
		return "", errAliStock
	}
	return auth.Token, nil
}

func (s *aliStockMount) readerLogin(ctx context.Context) (string, error) {
	token, err := s.login(ctx, s.readerName, s.readerPassword)
	if err != nil {
		return "", err
	}
	var user model.User
	if s.call(ctx, http.MethodGet, "/api/me", token, nil, &user) != nil ||
		user.ID != s.userID || !s.matchesReader(user) || user.Disabled {
		return "", errAliStock
	}
	return token, nil
}

func openListStockToken(value string) bool {
	if len(value) == 0 || len(value) > 12000 {
		return false
	}
	for _, ch := range value {
		if ch <= 32 || ch >= 127 {
			return false
		}
	}
	return true
}

func (s *aliStockMount) admin(ctx context.Context, method, route string, input, output any) error {
	if s.adminToken != "" {
		err := s.call(ctx, method, route, s.adminToken, input, output)
		if !errors.Is(err, errStockSession) {
			return err
		}
	}
	token, err := s.login(ctx, "admin", s.runtime.AdminPassword)
	if err != nil {
		return err
	}
	s.adminToken = token
	return s.call(ctx, method, route, token, input, output)
}

func (s *aliStockMount) provision(ctx context.Context) error {
	var identity model.User
	if s.admin(ctx, http.MethodGet, "/api/me", nil, &identity) != nil || identity.Username != "admin" || !identity.IsAdmin() {
		return errAliStock
	}
	guest, err := s.findUser(ctx, func(user model.User) bool { return user.IsGuest() })
	if err != nil || guest.ID == 0 {
		return errAliStock
	}
	if !guest.Disabled {
		guest.Disabled = true
		if s.admin(ctx, http.MethodPost, "/api/admin/user/update", guest, nil) != nil {
			return errAliStock
		}
		if s.admin(ctx, http.MethodGet, stockID("/api/admin/user/get", guest.ID), nil, &guest) != nil ||
			!guest.IsGuest() || !guest.Disabled {
			return errAliStock
		}
	}
	addition, err := json.Marshal(map[string]any{
		"use_online_api": true, "api_url_address": aliStockRenewURL, "refresh_token": s.refresh,
		"drive_type": s.space, "root_folder_id": s.root, "alipan_type": "default",
	})
	if err != nil {
		return errAliStock
	}
	var created struct {
		ID uint `json:"id"`
	}
	mount := model.Storage{MountPath: s.mountPath, Driver: aliDriver, Addition: string(addition),
		Remark: s.readerName, DisableIndex: true, EnableSign: true, CacheExpiration: 1}
	err = s.admin(ctx, http.MethodPost, "/api/admin/storage/create", mount, &created)
	s.storageID = created.ID
	if err != nil || s.storageID == 0 {
		return errAliStock
	}
	readerUser := model.User{Username: s.readerName, Password: s.readerPassword, BasePath: s.mountPath, Role: model.GENERAL}
	if s.admin(ctx, http.MethodPost, "/api/admin/user/create", readerUser, nil) != nil {
		return errAliStock
	}
	reader, err := s.findUser(ctx, s.matchesReader)
	if err != nil || reader.ID == 0 || reader.Disabled {
		return errAliStock
	}
	s.userID = reader.ID
	readerToken, err := s.readerLogin(ctx)
	if err != nil {
		return errAliStock
	}
	view := &openListRead{client: s.client, addition: openListAddition{Address: s.runtime.URL, Vendor: "aliyun",
		Username: s.readerName, Token: readerToken}}
	view.addition.RootFolderPath = "/"
	if view.Init(ctx) != nil {
		return errAliStock
	}
	s.reader = view
	s.snapshot()
	return nil
}

func stockID(route string, id uint) string {
	return route + "?id=" + strconv.FormatUint(uint64(id), 10)
}

func (s *aliStockMount) matchesMount(m model.Storage) bool {
	return m.ID != 0 && m.MountPath == s.mountPath && m.Driver == aliDriver && m.Remark == s.readerName
}

func (s *aliStockMount) matchesReader(u model.User) bool {
	return u.ID != 0 && u.Username == s.readerName && u.BasePath == s.mountPath && u.Role == model.GENERAL && u.Permission == 0
}

func stockFind[T any](ctx context.Context, s *aliStockMount, route string, match func(T) bool) (T, error) {
	var zero T
	for page := 1; page <= 16; page++ {
		var result struct {
			Content []T `json:"content"`
			Total   int `json:"total"`
		}
		endpoint := route + "?page=" + strconv.Itoa(page) + "&per_page=100"
		if err := s.admin(ctx, http.MethodGet, endpoint, nil, &result); err != nil {
			return zero, err
		}
		for _, item := range result.Content {
			if match(item) {
				return item, nil
			}
		}
		if len(result.Content) == 0 || page*100 >= result.Total {
			break
		}
	}
	return zero, errAliStock
}

func (s *aliStockMount) findUser(ctx context.Context, match func(model.User) bool) (model.User, error) {
	return stockFind(ctx, s, "/api/admin/user/list", match)
}

func (s *aliStockMount) readMount(ctx context.Context) (model.Storage, error) {
	var row model.Storage
	if s.storageID == 0 {
		return stockFind(ctx, s, "/api/admin/storage/list", s.matchesMount)
	}
	err := s.admin(ctx, http.MethodGet, stockID("/api/admin/storage/get", s.storageID), nil, &row)
	if err != nil || row.ID != s.storageID || !s.matchesMount(row) {
		return model.Storage{}, errAliStock
	}
	return row, nil
}

func (s *aliStockMount) absorb(row model.Storage) {
	var props aliStockAddition
	if json.Unmarshal([]byte(row.Addition), &props) == nil && openListStockToken(props.RefreshToken) {
		s.refresh = props.RefreshToken
	}
}

func (s *aliStockMount) snapshot() {
	ctx, cancel := context.WithTimeout(context.Background(), 4*time.Second)
	defer cancel()
	if row, err := s.readMount(ctx); err == nil {
		s.absorb(row)
	}
}

func (s *aliStockMount) finish() {
	ctx, cancel := context.WithTimeout(context.Background(), 6*time.Second)
	defer cancel()
	if row, err := s.readMount(ctx); err == nil {
		s.absorb(row)
		_ = s.admin(ctx, http.MethodPost, stockID("/api/admin/storage/delete", row.ID), nil, nil)
	}
	if s.userID != 0 {
		var row model.User
		if s.admin(ctx, http.MethodGet, stockID("/api/admin/user/get", s.userID), nil, &row) == nil &&
			row.ID == s.userID && s.matchesReader(row) {
			_ = s.admin(ctx, http.MethodPost, stockID("/api/admin/user/delete", row.ID), nil, nil)
		}
	} else if row, err := s.findUser(ctx, s.matchesReader); err == nil {
		_ = s.admin(ctx, http.MethodPost, stockID("/api/admin/user/delete", row.ID), nil, nil)
	}
}

var _ driver.Driver = (*aliStock)(nil)
