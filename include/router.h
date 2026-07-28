/**
 * router.h - 动态 HTTP 路由系统
 *
 * 支持：
 *   - 路径参数: /api/user/:id → 提取 id 参数
 *   - HTTP 方法: GET / POST / PUT / DELETE
 *   - 通配符: /static/\* → 匹配任意子路径
 *   - 异步处理器: handler 返回 coroutine，可 co_await
 *
 * 用法:
 *   Router router;
 *   router.get("/", handle_index);
 *   router.post("/api/login", handle_login);
 *   router.get("/api/user/:id", handle_get_user);
 *
 *   // 匹配路由
 *   auto match = router.match("GET", "/api/user/42");
 *   // match.found == true
 *   // match.params["id"] == "42"
 *   // match.handler 是对应的处理函数
 */
#pragma once

#include <string>
#include <vector>
#include <unordered_map>
#include <functional>
#include <sstream>
#include <regex>

// 路由匹配结果
struct RouteMatch {
    bool found = false;
    std::string handler_name;                    // 路由名称（用于调试）
    std::unordered_map<std::string, std::string> params;  // 路径参数
    std::string remaining_path;                  // 通配符匹配的剩余路径
};

// 路由条目
struct Route {
    std::string method;      // HTTP 方法: GET, POST, PUT, DELETE, *
    std::string pattern;     // 路径模式: /api/user/:id
    std::string name;        // 路由名称（用于调试）

    // 解析后的路径段
    std::vector<std::string> segments;
    std::vector<bool> is_param;   // 每个段是否是参数
    std::vector<bool> is_wildcard; // 每个段是否是通配符

    Route() = default;

    Route(const std::string& method, const std::string& pattern, const std::string& name)
        : method(method), pattern(pattern), name(name)
    {
        parse_pattern();
    }

    void parse_pattern() {
        std::istringstream ss(pattern);
        std::string segment;
        while (std::getline(ss, segment, '/')) {
            if (segment.empty()) continue;
            if (segment[0] == ':') {
                segments.push_back(segment.substr(1));
                is_param.push_back(true);
                is_wildcard.push_back(false);
            } else if (segment == "*") {
                segments.push_back("*");
                is_param.push_back(false);
                is_wildcard.push_back(true);
            } else {
                segments.push_back(segment);
                is_param.push_back(false);
                is_wildcard.push_back(false);
            }
        }
    }
};

// 路由器
class Router {
public:
    // 注册路由的方法
    void get(const std::string& pattern, const std::string& name = "") {
        add_route("GET", pattern, name);
    }

    void post(const std::string& pattern, const std::string& name = "") {
        add_route("POST", pattern, name);
    }

    void put(const std::string& pattern, const std::string& name = "") {
        add_route("PUT", pattern, name);
    }

    void del(const std::string& pattern, const std::string& name = "") {
        add_route("DELETE", pattern, name);
    }

    void any(const std::string& pattern, const std::string& name = "") {
        add_route("*", pattern, name);
    }

    // 匹配路由
    RouteMatch match(const std::string& method, const std::string& path) const {
        // 解析请求路径为段
        std::vector<std::string> path_segments;
        std::istringstream ss(path);
        std::string segment;
        while (std::getline(ss, segment, '/')) {
            if (!segment.empty()) {
                path_segments.push_back(segment);
            }
        }

        // 遍历所有路由，找到第一个匹配的
        for (const auto& route : routes_) {
            if (route.method != "*" && route.method != method) continue;

            RouteMatch result;
            if (match_route(route, path_segments, result)) {
                result.found = true;
                result.handler_name = route.name;
                return result;
            }
        }

        return RouteMatch{};  // 未找到
    }

    // 打印所有注册的路由（调试用）
    std::string dump() const {
        std::string result;
        for (const auto& r : routes_) {
            result += r.method + " " + r.pattern + " → " + r.name + "\n";
        }
        return result;
    }

private:
    void add_route(const std::string& method, const std::string& pattern, const std::string& name) {
        routes_.emplace_back(method, pattern, name.empty() ? pattern : name);
    }

    bool match_route(const Route& route, const std::vector<std::string>& path_segments,
                     RouteMatch& result) const {
        // 段数必须匹配（通配符除外）
        if (!has_wildcard(route) && route.segments.size() != path_segments.size()) {
            return false;
        }

        // 如果有通配符，路径段数必须 >= 固定段数
        if (has_wildcard(route) && path_segments.size() < route.segments.size() - 1) {
            return false;
        }

        std::string remaining;

        for (size_t i = 0; i < route.segments.size(); i++) {
            if (route.is_wildcard[i]) {
                // 通配符：收集剩余所有段
                for (size_t j = i; j < path_segments.size(); j++) {
                    if (!remaining.empty()) remaining += "/";
                    remaining += path_segments[j];
                }
                result.remaining_path = remaining;
                return true;
            }

            if (i >= path_segments.size()) return false;

            if (route.is_param[i]) {
                // 参数：提取值
                result.params[route.segments[i]] = path_segments[i];
            } else {
                // 静态段：必须完全匹配
                if (route.segments[i] != path_segments[i]) return false;
            }
        }

        return true;
    }

    bool has_wildcard(const Route& route) const {
        for (bool w : route.is_wildcard) {
            if (w) return true;
        }
        return false;
    }

    std::vector<Route> routes_;
};
