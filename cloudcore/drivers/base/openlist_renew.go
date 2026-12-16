package base

import (
	"context"
	"encoding/json"
	"errors"
	"net/url"
	"strings"

	"github.com/OpenListTeam/OpenList/v4/internal/errs"
)

type OpenListTokens struct {
	AccessToken  string      `json:"access_token"`
	RefreshToken string      `json:"refresh_token"`
	ExpiresIn    json.Number `json:"expires_in"`
}

// RefreshOpenListTokens uses only the public APIPages issuer selected by the
// embedded adapter, without passing app secrets or following redirects.
func RefreshOpenListTokens(endpoint, driver, refresh string) (OpenListTokens, error) {
	var tokens OpenListTokens
	if !IsOpenListProviderURL(endpoint, "api.oplist.org") {
		return tokens, errors.New("OpenList token issuer rejected")
	}
	ctx, cancel := context.WithTimeout(context.Background(), DefaultTimeout)
	defer cancel()
	response, err := NoRedirectClient.R().SetContext(ctx).SetResult(&tokens).
		SetQueryParams(map[string]string{"refresh_ui": refresh, "server_use": "true", "driver_txt": driver}).Get(endpoint)
	if err != nil {
		if errs.CloudTransportFailure(err) == errs.CloudNetwork {
			return OpenListTokens{}, errs.CloudNetwork
		}
		return OpenListTokens{}, errs.CloudRenewUnavailable
	}
	if !response.IsSuccess() || strings.TrimSpace(tokens.AccessToken) == "" ||
		strings.TrimSpace(tokens.RefreshToken) == "" {
		return OpenListTokens{}, errs.CloudRenewFailure(response.StatusCode(), response.Body())
	}
	return tokens, nil
}

// IsOpenListProviderURL checks API links such as OneDrive pagination before the
// adapter attaches bearer credentials. Media links use a separate download flow.
func IsOpenListProviderURL(value, host string) bool {
	u, err := url.Parse(value)
	return err == nil && u.Scheme == "https" && u.User == nil &&
		strings.EqualFold(u.Hostname(), host) && (u.Port() == "" || u.Port() == "443")
}
