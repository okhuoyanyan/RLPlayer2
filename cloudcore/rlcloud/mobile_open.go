package main

import (
	"context"
	"encoding/json"
	"encoding/xml"
	"errors"
	"fmt"
	"net/http"
	"net/url"
	"regexp"
	"strconv"
	"strings"
	"time"

	"github.com/OpenListTeam/OpenList/v4/drivers/base"
	"github.com/OpenListTeam/OpenList/v4/internal/driver"
	"github.com/OpenListTeam/OpenList/v4/internal/model"
	"github.com/OpenListTeam/OpenList/v4/internal/op"
	"github.com/OpenListTeam/OpenList/v4/pkg/utils"
)

// China Mobile partner Personal Cloud API, public help documents 51, 67, 91,
// 142, 179 and 180. Only partner-issued credentials and read operations apply.
const mobileOpenOrigin = "https://miniapp.yun.139.com"

var mobilePhone = regexp.MustCompile(`^\+?[0-9]{5,20}$`)

type mobileOpen struct {
	model.Storage
	addition    mobileAddition
	nextRenewal time.Time
}

type mobileAddition struct {
	driver.RootID
	AppID         string `json:"app_id"`
	AppSecret     string `json:"app_secret"`
	DeviceID      string `json:"device_id"`
	ChannelID     string `json:"channel_id"`
	AccessToken   string `json:"access_token"`
	PreviousToken string `json:"refresh_token"`
	ExpiresAt     string `json:"expires_at"`
	OwnerMSISDN   string `json:"owner_msisdn"`
}

func init() { op.RegisterDriver(func() driver.Driver { return &mobileOpen{} }) }

func (d *mobileOpen) Config() driver.Config {
	return driver.Config{Name: "139CloudOpen", DefaultRoot: "root"}
}
func (d *mobileOpen) GetAddition() driver.Additional { return &d.addition }
func (d *mobileOpen) GetRootId() string              { return d.addition.RootFolderID }
func (d *mobileOpen) Drop(context.Context) error     { return nil }

func (d *mobileOpen) Init(ctx context.Context) error {
	if d.addition.OwnerMSISDN != "" && !mobilePhone.MatchString(d.addition.OwnerMSISDN) {
		return errors.New("移动云盘文件宿主号码格式无效")
	}
	if d.addition.ExpiresAt != "" {
		expires, err := strconv.ParseInt(d.addition.ExpiresAt, 10, 64)
		if err != nil || expires <= 0 {
			return errors.New("移动云盘授权的过期时间无效")
		}
		if time.Now().UnixMilli() >= expires {
			return d.refresh(ctx)
		}
	}
	if d.addition.AccessToken == "" {
		return d.refresh(ctx)
	}
	return nil // The host validates the authorized root before saving the mount.
}

func (d *mobileOpen) refresh(ctx context.Context) error {
	previous := d.addition.AccessToken
	if previous == "" {
		previous = d.addition.PreviousToken
	}
	if previous == "" {
		return errors.New("缺少移动云盘官方授权令牌")
	}
	res, err := base.NoRedirectClient.R().SetContext(ctx).
		SetHeader("Content-Type", "application/json").SetHeader("Accept", "application/json").
		SetBody(map[string]string{"appId": d.addition.AppID, "appSecret": d.addition.AppSecret, "refreshToken": previous}).
		Post(mobileOpenOrigin + "/open-mpplatform/oauth2/refreshToken")
	if err != nil || res.StatusCode() != http.StatusOK {
		return errors.New("移动云盘授权已失效或续期失败")
	}
	var response struct {
		Code *int `json:"code"`
		Data struct {
			Token string `json:"accesstoken"`
			Hours int64  `json:"expiresIn"`
		} `json:"data"`
	}
	if json.Unmarshal(res.Body(), &response) != nil || response.Code == nil || *response.Code != 0 ||
		strings.TrimSpace(response.Data.Token) == "" || response.Data.Hours <= 0 || response.Data.Hours > int64((1<<63-1)/time.Hour) {
		return errors.New("移动云盘拒绝授权续期")
	}
	d.addition.AccessToken = response.Data.Token
	d.addition.ExpiresAt = strconv.FormatInt(time.Now().Add(time.Duration(response.Data.Hours)*time.Hour).UnixMilli(), 10)
	return nil
}

func (d *mobileOpen) refreshBeforeExpiry(ctx context.Context) (bool, error) {
	millis, err := strconv.ParseInt(d.addition.ExpiresAt, 10, 64)
	if err != nil {
		return false, nil
	}
	now := time.Now()
	expires := time.UnixMilli(millis)
	if expires.Sub(now) > 24*time.Hour || (now.Before(expires) && now.Before(d.nextRenewal)) {
		return false, nil
	}
	d.nextRenewal = now.Add(time.Hour)
	if err := d.refresh(ctx); err != nil && !now.Before(expires) {
		return true, err
	}
	// A temporarily unavailable refresh service need not invalidate a still-live grant.
	return true, nil
}

type mobileResult struct {
	XMLName xml.Name `xml:"result"`
	Code    string   `xml:"resultCode,attr"`
	URL     string   `xml:"String"`
	Disk    *struct {
		Count   *int `xml:"nodeCount"`
		Folders []struct {
			ID      string `xml:"catalogID"`
			Name    string `xml:"catalogName"`
			Updated string `xml:"updateTime"`
		} `xml:"catalogList>catalogInfo"`
		Files []struct {
			ID      string `xml:"contentID"`
			Name    string `xml:"contentName"`
			Size    *int64 `xml:"contentSize"`
			Updated string `xml:"updateTime"`
			Digest  string `xml:"digest"`
			Owner   string `xml:"owner"`
			Removed int    `xml:"tombstoned"`
		} `xml:"contentList>contentInfo"`
	} `xml:"getDiskResult"`
}

func (d *mobileOpen) request(ctx context.Context, route string, data any) (mobileResult, error) {
	var reading mobileResult
	payload, err := xml.Marshal(data)
	if err != nil {
		return reading, errors.New("无法编码移动云盘请求")
	}
	renewed, err := d.refreshBeforeExpiry(ctx)
	if err != nil {
		return reading, err
	}
	for attempt := 0; attempt < 2; attempt++ {
		res, err := base.NoRedirectClient.R().SetContext(ctx).
			SetHeaders(map[string]string{"Content-Type": "text/xml; charset=UTF-8", "Accept": "text/xml",
				"appid": d.addition.AppID, "secretkey": d.addition.AppSecret, "accesstoken": d.addition.AccessToken,
				"deviceid": d.addition.DeviceID, "channelid": d.addition.ChannelID}).
			SetBody(append([]byte(xml.Header), payload...)).Post(mobileOpenOrigin + route)
		if err != nil {
			return reading, errors.New("移动云盘开放平台连接失败")
		}
		reading = mobileResult{}
		parsed := xml.Unmarshal(res.Body(), &reading) == nil
		if parsed && res.StatusCode() == http.StatusOK && reading.Code == "0" {
			return reading, nil
		}
		expired := res.StatusCode() == http.StatusUnauthorized || (parsed && (reading.Code == "200000401" || reading.Code == "200000404"))
		if attempt == 0 && expired && !renewed {
			if err := d.refresh(ctx); err != nil {
				return reading, err
			}
			continue
		}
		return reading, fmt.Errorf("移动云盘拒绝操作 (HTTP %d)", res.StatusCode())
	}
	return reading, errors.New("移动云盘拒绝授权")
}

type mobileListRequest struct {
	XMLName         xml.Name `xml:"getDisk"`
	CatalogID       string   `xml:"catalogID"`
	ShareCatalog    string   `xml:"entryShareCatalogID"`
	FilterType      int      `xml:"filterType"`
	CatalogSortType int      `xml:"catalogSortType"`
	ContentType     int      `xml:"contentType"`
	ContentSortType int      `xml:"contentSortType"`
	SortDirection   int      `xml:"sortDirection"`
	StartNumber     int      `xml:"startNumber"`
	EndNumber       int      `xml:"endNumber"`
	CatalogType     int      `xml:"catalogType"`
}

type mobileFile struct {
	model.Object
	owner string
}

func (d *mobileOpen) List(ctx context.Context, dir model.Obj, _ model.ListArgs) ([]model.Obj, error) {
	const pageSize = 100
	var objects []model.Obj
	seen := make(map[string]bool)
	for start := 1; ; start += pageSize {
		response, err := d.request(ctx, "/richlifeApp/devapp/getdisk", mobileListRequest{CatalogID: dir.GetID(), StartNumber: start, EndNumber: start + pageSize - 1})
		if err != nil {
			return nil, err
		}
		page := response.Disk
		if page == nil || page.Count == nil || *page.Count < 0 {
			return nil, errors.New("移动云盘开放平台目录响应不完整")
		}
		before := len(seen)
		for _, node := range page.Folders {
			if node.ID == "" || node.Name == "" || seen["dir:"+node.ID] {
				continue
			}
			seen["dir:"+node.ID] = true
			modified, _ := time.Parse("20060102150405", node.Updated)
			objects = append(objects, &model.Object{ID: node.ID, Name: node.Name, Modified: modified, IsFolder: true})
		}
		for _, node := range page.Files {
			if node.ID == "" || node.Name == "" || seen["file:"+node.ID] {
				continue
			}
			seen["file:"+node.ID] = true
			if node.Removed != 0 {
				continue
			}
			size := int64(-1)
			if node.Size != nil {
				size = *node.Size
			}
			modified, _ := time.Parse("20060102150405", node.Updated)
			objects = append(objects, &mobileFile{Object: model.Object{ID: node.ID, Name: node.Name, Size: size, Modified: modified,
				HashInfo: utils.NewHashInfo(utils.MD5, node.Digest)}, owner: node.Owner})
		}
		if len(seen) >= *page.Count {
			return objects, nil
		}
		if len(seen) == before {
			return nil, errors.New("移动云盘开放平台目录分页未推进")
		}
	}
}

type mobileDownloadRequest struct {
	XMLName      xml.Name `xml:"downloadRequest"`
	ContentID    string   `xml:"contentID"`
	Owner        string   `xml:"OwnerMSISDN"`
	ShareCatalog string   `xml:"entryShareCatalogID"`
}

func (d *mobileOpen) Link(ctx context.Context, file model.Obj, _ model.LinkArgs) (*model.Link, error) {
	if file.GetID() == "" || strings.ContainsRune(file.GetID(), '|') {
		return nil, errors.New("移动云盘文件标识无效")
	}
	owner := d.addition.OwnerMSISDN
	if item, ok := file.(*mobileFile); ok && owner == "" && mobilePhone.MatchString(item.owner) {
		owner = item.owner
	}
	response, err := d.request(ctx, "/richlifeApp/devapp/downloadRequest", mobileDownloadRequest{ContentID: file.GetID(), Owner: owner})
	if err != nil {
		return nil, err
	}
	address := strings.TrimSpace(response.URL)
	u, err := url.ParseRequestURI(address)
	if err != nil || u.Scheme != "https" || u.Hostname() == "" || u.User != nil || u.Fragment != "" || strings.ContainsRune(address, '#') {
		return nil, errors.New("移动云盘没有提供有效的 HTTPS 下载地址")
	}
	return &model.Link{URL: address}, nil // App credentials never accompany the CDN URL.
}
