// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "common/proxy_settings.h"

#include "base/strings.h"
#include "base/url.h"
#include "common/gsettings_keyfile.h"

namespace cutefish::core {

static const std::string kProxyGroup = "system/proxy";

static std::string serverGroup(const std::string& scheme)
{
    return kProxyGroup + "/" + scheme;
}

static const keyfile::Group& groupOf(const std::map<std::string, keyfile::Group>& groups, const std::string& name)
{
    static const keyfile::Group empty;
    const auto found = groups.find(name);
    return found == groups.end() ? empty : found->second;
}

static std::string valueOf(const keyfile::Group& group, const std::string& key)
{
    const auto found = group.find(key);
    return found == group.end() ? std::string() : found->second;
}

static ProxySettings::Server loadServer(const keyfile::Group& values, int defaultPort)
{
    ProxySettings::Server server;
    server.host = gsettings::toString(valueOf(values, "host"));
    server.port = gsettings::toInt(valueOf(values, "port"), defaultPort);
    return server;
}

static void saveServer(const std::string& scheme, const ProxySettings::Server& server)
{
    keyfile::writeGroup(gsettings::path(), serverGroup(scheme),
                        {{"host", gsettings::stringValue(server.host)}, {"port", gsettings::intValue(server.port)}});
}

static std::string modeName(ProxySettings::Mode mode)
{
    switch (mode) {
    case ProxySettings::Auto:
        return "auto";
    case ProxySettings::Manual:
        return "manual";
    default:
        return "none";
    }
}

static ProxySettings::Mode modeFromName(const std::string& name)
{
    if (name == "auto")
        return ProxySettings::Auto;
    if (name == "manual")
        return ProxySettings::Manual;
    return ProxySettings::None;
}

ProxySettings ProxySettings::load()
{
    const std::map<std::string, keyfile::Group> groups = keyfile::read(gsettings::path());
    const keyfile::Group& proxy = groupOf(groups, kProxyGroup);
    const keyfile::Group& http = groupOf(groups, serverGroup("http"));

    ProxySettings settings;
    settings.mode = modeFromName(gsettings::toString(valueOf(proxy, "mode")));
    settings.autoconfigUrl = gsettings::toString(valueOf(proxy, "autoconfig-url"));
    settings.ignoreHosts = gsettings::toStringList(valueOf(proxy, "ignore-hosts"), settings.ignoreHosts);

    settings.http = loadServer(http, settings.http.port);
    settings.httpUseAuthentication = gsettings::toBool(valueOf(http, "use-authentication"), false);
    settings.httpUser = gsettings::toString(valueOf(http, "authentication-user"));
    settings.httpPassword = gsettings::toString(valueOf(http, "authentication-password"));

    settings.https = loadServer(groupOf(groups, serverGroup("https")), 0);
    settings.ftp = loadServer(groupOf(groups, serverGroup("ftp")), 0);
    settings.socks = loadServer(groupOf(groups, serverGroup("socks")), 0);
    return settings;
}

void ProxySettings::save() const
{
    // Servers first: watchers react to the mode, so it lands after what it points at.
    saveServer("http", http);
    saveServer("https", https);
    saveServer("ftp", ftp);
    saveServer("socks", socks);
    keyfile::writeGroup(gsettings::path(), kProxyGroup,
                        {{"mode", gsettings::stringValue(modeName(mode))},
                         {"autoconfig-url", gsettings::stringValue(autoconfigUrl)}});
}

ProxySettings::Server ProxySettings::effectiveHttps() const
{
    return https.host.empty() ? http : https;
}

namespace proxy {

static std::string userInfo(const std::string& user, const std::string& password)
{
    std::string result = cutefish::base::url::percentEncoded(user);
    if (!password.empty())
        result += ':' + cutefish::base::url::percentEncoded(password);
    return result + '@';
}

// The server as "[user[:password]@]host:port". A host field may hold the
// credentials too, as they stand in a URL; those win over `credentials`.
static std::string authority(const ProxySettings::Server& server, const std::string& credentials = {})
{
    std::string host = server.host;
    std::string user = credentials;
    if (const size_t at = host.rfind('@'); at != std::string::npos) {
        const std::string embedded = host.substr(0, at);
        const size_t colon = embedded.find(':');
        user = userInfo(cutefish::base::url::percentDecoded(embedded.substr(0, colon)),
                        colon == std::string::npos
                                ? std::string()
                                : cutefish::base::url::percentDecoded(embedded.substr(colon + 1)));
        host.erase(0, at + 1);
    }
    if (host.find(':') != std::string::npos && !host.starts_with('['))
        host = '[' + host + ']';
    return user + host + ':' + std::to_string(server.port);
}

std::vector<std::string> names()
{
    static const char* const lower[] = {"http_proxy", "https_proxy", "ftp_proxy", "all_proxy", "no_proxy"};
    std::vector<std::string> result;
    for (const char* name : lower) {
        result.push_back(name);
        result.push_back(base::strings::toAsciiUpper(name));
    }
    return result;
}

std::map<std::string, std::string> variables(const ProxySettings& settings)
{
    std::map<std::string, std::string> lower;
    // A PAC script cannot be expressed as variables, so auto mode starts applications direct.
    if (settings.mode != ProxySettings::Manual)
        return lower;

    std::string credentials;
    if (settings.httpUseAuthentication && !settings.httpUser.empty())
        credentials = userInfo(settings.httpUser, settings.httpPassword);

    if (settings.http.isValid())
        lower["http_proxy"] = "http://" + authority(settings.http, credentials);

    const ProxySettings::Server https = settings.effectiveHttps();
    if (https.isValid()) {
        const std::string httpsCredentials = https == settings.http ? credentials : std::string();
        lower["https_proxy"] = "http://" + authority(https, httpsCredentials);
    }

    if (settings.ftp.isValid())
        lower["ftp_proxy"] = "http://" + authority(settings.ftp);

    // curl reads a bare socks:// as SOCKS4; proxy clients all speak SOCKS5.
    if (settings.socks.isValid())
        lower["all_proxy"] = "socks5://" + authority(settings.socks);

    if (lower.empty())
        return lower;

    std::string noProxy;
    for (const std::string& host : settings.ignoreHosts) {
        if (!noProxy.empty())
            noProxy += ',';
        // GIO's "*.example.com" is ".example.com" to curl and Go.
        noProxy += host.starts_with("*.") ? host.substr(1) : host;
    }
    if (!settings.ignoreHosts.empty())
        lower["no_proxy"] = noProxy;

    std::map<std::string, std::string> result;
    for (const auto& [name, value] : lower) {
        result[name] = value;
        result[base::strings::toAsciiUpper(name)] = value;
    }
    return result;
}

void apply(Environment& environment, const ProxySettings& settings)
{
    for (const std::string& name : names())
        environment.erase(name);

    for (const auto& [name, value] : variables(settings))
        environment[name] = value;
}

void apply(Environment& environment)
{
    proxy::apply(environment, ProxySettings::load());
}

} // namespace proxy

} // namespace cutefish::core
