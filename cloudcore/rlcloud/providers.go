package main

import (
	"encoding/json"
	"errors"
	"regexp"
	"strings"

	"github.com/OpenListTeam/OpenList/v4/internal/driver"
)

type provider struct {
	required, optional, rotation []string
	defaults                     map[string]any
}

type openListGrant struct{ driver, renew string }

var openListGrants = map[string]openListGrant{
	"baidu":    {"BaiduNetdisk", "https://api.oplist.org/baiduyun/renewapi"},
	"115":      {"115 Open", ""},
	"123":      {"123 Open", "https://api.oplist.org/123cloud/renewapi"},
	"onedrive": {"Onedrive", "https://api.oplist.org/onedrive/renewapi"},
	"google":   {"GoogleDrive", "https://api.oplist.org/googleui/renewapi"},
	"aliyun":   {aliStockName, ""},
}

var providers = map[string]provider{
	"139CloudOpen":     {required: []string{"app_id", "app_secret", "device_id", "channel_id"}, optional: []string{"access_token", "refresh_token", "expires_at", "owner_msisdn"}, rotation: []string{"access_token", "expires_at"}},
	"189CloudOpen":     {required: []string{"app_secret", "access_token"}},
	"BaiduNetdisk":     {required: []string{"client_id", "client_secret", "refresh_token"}, rotation: []string{"refresh_token"}, defaults: map[string]any{"download_api": "official", "order_by": "name", "order_direction": "asc"}},
	"QuarkTV":          {required: []string{"refresh_token", "device_id"}, optional: []string{"query_token"}, rotation: []string{"refresh_token"}, defaults: map[string]any{"order_by": "file_name", "order_direction": "asc", "link_method": "download"}},
	"Quark":            {required: []string{"cookie"}, rotation: []string{"cookie"}, defaults: map[string]any{"order_by": "file_name", "order_direction": "asc", "use_transcoding_address": false}},
	"QuarkOpen":        {required: []string{"app_id", "sign_key", "access_token"}, defaults: map[string]any{"order_by": "none", "order_direction": "asc"}},
	"AliyundriveOpen":  {required: []string{"client_id", "client_secret", "refresh_token"}, optional: []string{"drive_type"}, rotation: []string{"refresh_token"}, defaults: map[string]any{"alipan_type": "default", "drive_type": "resource"}},
	aliStockName:       {required: []string{"refresh_token"}, optional: []string{"drive_type"}, rotation: []string{"refresh_token"}, defaults: map[string]any{"drive_type": "resource"}},
	"115 Open":         {required: []string{"refresh_token"}, optional: []string{"access_token"}, rotation: []string{"access_token", "refresh_token"}, defaults: map[string]any{"limit_rate": 1, "page_size": 200}},
	openListReadName:   {required: []string{"url", "vendor"}, optional: []string{"username", "password", "otp_code", "token", "meta_password"}, rotation: []string{"token"}},
	"123 Open":         {required: []string{"ClientID", "ClientSecret"}, rotation: []string{"refresh_token"}},
	"Onedrive":         {required: []string{"client_id", "refresh_token"}, optional: []string{"client_secret", "region", "tenant", "redirect_uri"}, rotation: []string{"refresh_token"}, defaults: map[string]any{"region": "global", "tenant": "common"}},
	"GoogleDrive":      {required: []string{"client_id", "client_secret", "refresh_token"}, rotation: []string{"refresh_token"}},
	rcloneGoogleName:   {required: []string{"token"}, rotation: []string{"token"}},
	rcloneOneDriveName: {required: []string{"token", "drive_id", "drive_type"}, rotation: []string{"token"}},
}

var tenantName = regexp.MustCompile(`^[a-zA-Z0-9](?:[a-zA-Z0-9.-]{0,251}[a-zA-Z0-9])?$`)

func driverConfig(d driver.Driver, cfg initConfig) (map[string]string, error) {
	fields := make(map[string]json.RawMessage)
	if err := json.Unmarshal(cfg.Addition, &fields); err != nil || fields == nil {
		return nil, errors.New("网盘连接参数必须是对象")
	}
	var rootKey string
	switch d.(type) {
	case driver.IRootId:
		rootKey = "root_folder_id"
	case driver.IRootPath:
		rootKey = "root_folder_path"
	}
	if rootKey != "" {
		root := cfg.Root
		if root == "" {
			_ = json.Unmarshal(fields[rootKey], &root)
		}
		if root == "" {
			root = d.Config().DefaultRoot
		}
		fields[rootKey], _ = json.Marshal(root)
	}
	input := map[string]string{}
	p, commercial := providers[cfg.Driver]
	if !commercial && cfg.Driver != "Local" && cfg.Driver != "WebDav" && cfg.Driver != "S3" {
		return nil, errors.New("不支持该网盘驱动")
	}
	if commercial {
		var authSource string
		var grant openListGrant
		if cfg.Driver == aliStockName && cfg.MountID == "" {
			return nil, errors.New("阿里云盘实例或挂载目录标识无效")
		}
		if raw, present := fields["auth_source"]; present {
			if json.Unmarshal(raw, &authSource) != nil || authSource != "openlist" {
				return nil, errors.New("不支持的网盘授权来源")
			}
			for _, allowed := range openListGrants {
				if allowed.driver == cfg.Driver {
					grant = allowed
					break
				}
			}
			if grant.driver == "" {
				return nil, errors.New("此网盘不支持 OpenList 授权凭据")
			}
			p.required, p.optional = []string{"refresh_token"}, nil
			switch cfg.Driver {
			case "BaiduNetdisk":
				p.optional = []string{"access_token"}
			case "115 Open":
				p.required = []string{"access_token", "refresh_token"}
			case "Onedrive":
				p.optional = []string{"region"}
			case aliStockName:
				p.optional = []string{"drive_type"}
			}
		}
		if cfg.Driver == aliStockName && grant.driver != aliStockName {
			return nil, errors.New("阿里云盘挂载需要 OpenList 公共授权")
		}
		approved := make(map[string]json.RawMessage)
		if rootKey != "" {
			approved[rootKey] = fields[rootKey]
		}
		for name, value := range p.defaults {
			approved[name], _ = json.Marshal(value)
		}
		if grant.renew != "" {
			approved["use_online_api"] = json.RawMessage("true")
			approved["api_url_address"], _ = json.Marshal(grant.renew)
		}
		if authSource == "openlist" && cfg.Driver == "115 Open" {
			approved["openlist_grant"] = json.RawMessage("true")
		}
		for _, key := range append(append([]string(nil), p.required...), p.optional...) {
			var value string
			if json.Unmarshal(fields[key], &value) == nil && strings.TrimSpace(value) != "" {
				approved[key] = fields[key]
				input[key] = value
			}
		}
		for _, key := range p.required {
			if input[key] == "" {
				return nil, errors.New("缺少网盘授权字段 " + key)
			}
		}
		if cfg.Driver == "139CloudOpen" && input["access_token"] == "" && input["refresh_token"] == "" {
			return nil, errors.New("缺少移动云盘官方授权令牌")
		}
		if region := input["region"]; region != "" && region != "global" && region != "cn" && region != "us" && region != "de" {
			return nil, errors.New("不支持的 OneDrive 区域")
		}
		if grant.driver == "Onedrive" && input["region"] != "" && input["region"] != "global" {
			return nil, errors.New("OpenList 公共授权仅支持全球版 OneDrive")
		}
		if grant.driver == "BaiduNetdisk" && input["access_token"] != "" {
			// The upstream driver uses Go's default JSON field name.
			approved["AccessToken"] = approved["access_token"]
			delete(approved, "access_token")
		}
		if grant.driver == "123 Open" {
			approved["RefreshToken"] = approved["refresh_token"]
			delete(approved, "refresh_token")
		}
		if tenant := input["tenant"]; tenant != "" && !tenantName.MatchString(tenant) {
			return nil, errors.New("OneDrive 租户无效")
		}
		if drive := input["drive_type"]; (cfg.Driver == "AliyundriveOpen" || cfg.Driver == aliStockName) && drive != "" && drive != "default" && drive != "resource" && drive != "backup" {
			return nil, errors.New("不支持的阿里云盘空间")
		}
		if cfg.Driver == rcloneOneDriveName && input["drive_type"] != "personal" && input["drive_type"] != "business" {
			return nil, errors.New("不支持的 OneDrive 空间")
		}
		fields = approved // only fixed refresh endpoints and driver options
	}
	data, err := json.Marshal(fields)
	if err != nil {
		return nil, err
	}
	if err := json.Unmarshal(data, d.GetAddition()); err != nil {
		return nil, err
	}
	if stock, ok := d.(*aliStock); ok && !aliRootID.MatchString(stock.GetRootId()) {
		return nil, errors.New("阿里云盘目录标识无效")
	}
	if mount, ok := d.(*openListRead); ok {
		if cfg.MountID == "" {
			return nil, errors.New("OpenList 连接未提供挂载标识")
		}
		if err := mount.validate(); err != nil {
			return nil, err
		}
	}
	return input, nil
}

func rotationKeys(name string, grant bool) []string {
	if name == "BaiduNetdisk" && grant {
		return []string{"access_token", "refresh_token"}
	}
	return providers[name].rotation
}

func (h *storageHandle) rotatedTokens() (map[string]string, error) {
	changed := map[string]string{}
	name := h.drv.Config().Name
	keys := rotationKeys(name, h.openListGrant)
	if len(keys) == 0 {
		return changed, nil
	}
	if baidu, ok := h.drv.(interface{ ListingCredentials() (string, string) }); ok {
		access, refresh := baidu.ListingCredentials()
		values := map[string]string{"access_token": access, "refresh_token": refresh}
		for _, key := range keys {
			value := values[key]
			if value != "" && value != h.inputTokens[key] {
				changed[key] = value
			}
		}
		return changed, nil
	}
	if openlist, ok := h.drv.(*openListRead); ok {
		if token := openlist.addition.Token; token != "" && token != h.inputTokens["token"] {
			changed["token"] = token
		}
		return changed, nil
	}
	h.driverMu.Lock()
	defer h.driverMu.Unlock()
	raw, err := json.Marshal(h.drv.GetAddition())
	if err != nil {
		return nil, err
	}
	var fields map[string]json.RawMessage
	if err := json.Unmarshal(raw, &fields); err != nil {
		return nil, err
	}
	for _, key := range keys {
		var value string
		field := key
		if name == "123 Open" && key == "refresh_token" {
			field = "RefreshToken"
		}
		if json.Unmarshal(fields[field], &value) == nil && value != "" && value != h.inputTokens[key] {
			changed[key] = value
		}
	}
	return changed, nil
}
