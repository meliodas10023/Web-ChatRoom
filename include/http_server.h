/**
 * http_server.h - 简单 HTTP 解析和路由
 *
 * 提供：
 *   - HttpRequest:   解析 HTTP 请求
 *   - HttpResponse:  构建 HTTP 响应
 *   - HttpRouter:    路由注册和匹配
 */
#pragma once

#include "coro_net.h"
#include <string>
#include <map>
#include <functional>
#include <sstream>
#include <algorithm>

// ==================== HttpRequest ====================

struct HttpRequest {
    std::string method;
    std::string path;
    std::string version;
    std::map<std::string, std::string> headers;
    std::string body;
    std::map<std::string, std::string> params;  // query params

    bool parse(const std::string& raw) {
        size_t pos = raw.find("\r\n");
        if (pos == std::string::npos) return false;

        // 请求行: GET /path?a=1 HTTP/1.1
        std::string request_line = raw.substr(0, pos);
        size_t sp1 = request_line.find(' ');
        size_t sp2 = request_line.rfind(' ');
        if (sp1 == std::string::npos || sp1 == sp2) return false;

        method = request_line.substr(0, sp1);
        std::string full_path = request_line.substr(sp1 + 1, sp2 - sp1 - 1);
        version = request_line.substr(sp2 + 1);

        // 分离 path 和 query string
        size_t qpos = full_path.find('?');
        if (qpos != std::string::npos) {
            path = full_path.substr(0, qpos);
            parse_query(full_path.substr(qpos + 1));
        } else {
            path = full_path;
        }

        // 解析 headers
        size_t hdr_start = pos + 2;
        while (true) {
            size_t line_end = raw.find("\r\n", hdr_start);
            if (line_end == std::string::npos || line_end == hdr_start) break;
            std::string line = raw.substr(hdr_start, line_end - hdr_start);
            size_t colon = line.find(':');
            if (colon != std::string::npos) {
                std::string key = line.substr(0, colon);
                std::string val = line.substr(colon + 1);
                // trim leading spaces
                while (!val.empty() && val[0] == ' ') val.erase(0, 1);
                // lowercase key
                std::transform(key.begin(), key.end(), key.begin(), ::tolower);
                headers[key] = val;
            }
            hdr_start = line_end + 2;
        }

        // body
        size_t body_start = raw.find("\r\n\r\n");
        if (body_start != std::string::npos) {
            body = raw.substr(body_start + 4);
        }

        return true;
    }

    // 从 body 中提取简易 JSON 字段（不引入第三方库）
    std::string json_get(const std::string& key) const {
        std::string search = "\"" + key + "\"";
        size_t pos = body.find(search);
        if (pos == std::string::npos) return "";
        pos = body.find(':', pos + search.size());
        if (pos == std::string::npos) return "";
        pos++;
        while (pos < body.size() && (body[pos] == ' ' || body[pos] == '\t')) pos++;
        if (pos >= body.size()) return "";

        if (body[pos] == '"') {
            size_t end = body.find('"', pos + 1);
            if (end == std::string::npos) return "";
            return body.substr(pos + 1, end - pos - 1);
        }
        // number or bool
        size_t end = pos;
        while (end < body.size() && body[end] != ',' && body[end] != '}' &&
               body[end] != ' ' && body[end] != '\n')
            end++;
        return body.substr(pos, end - pos);
    }

    std::string header(const std::string& key) const {
        std::string lkey = key;
        std::transform(lkey.begin(), lkey.end(), lkey.begin(), ::tolower);
        auto it = headers.find(lkey);
        return it != headers.end() ? it->second : "";
    }

    std::string cookie(const std::string& name) const {
        std::string cookies = header("cookie");
        if (cookies.empty()) return "";
        std::string search = name + "=";
        size_t pos = cookies.find(search);
        if (pos == std::string::npos) return "";
        size_t start = pos + search.size();
        size_t end = cookies.find(';', start);
        if (end == std::string::npos) end = cookies.size();
        return cookies.substr(start, end - start);
    }

private:
    void parse_query(const std::string& qs) {
        size_t pos = 0;
        while (pos < qs.size()) {
            size_t amp = qs.find('&', pos);
            if (amp == std::string::npos) amp = qs.size();
            std::string pair = qs.substr(pos, amp - pos);
            size_t eq = pair.find('=');
            if (eq != std::string::npos) {
                params[url_decode(pair.substr(0, eq))] = url_decode(pair.substr(eq + 1));
            }
            pos = amp + 1;
        }
    }
/*
%xx 十六进制转字符
遇到%，读取后面 2 位十六进制数字，转为 ASCII 字符；
%20 → 空格，%2B → +，%E4%B8%AD → 中
+ 替换为空格
QueryString 规范中 + 等价于空格
*/
    static std::string url_decode(const std::string& s) {
        std::string result;
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '%' && i + 2 < s.size()) {
                int val = 0;
                std::sscanf(s.c_str() + i + 1, "%2x", &val);
                result += (char)val;
                i += 2;
            } else if (s[i] == '+') {
                result += ' ';
            } else {
                result += s[i];
            }
        }
        return result;
    }
};

// ==================== HttpResponse ====================

struct HttpResponse {
    int status = 200;
    std::string status_text = "OK";
    std::map<std::string, std::string> headers;
    std::string body;

    HttpResponse() {
        headers["Content-Type"] = "text/html; charset=utf-8";
    }

    static HttpResponse ok(const std::string& body, const std::string& content_type = "text/html; charset=utf-8") {
        HttpResponse r;
        r.body = body;
        r.headers["Content-Type"] = content_type;
        return r;
    }

    static HttpResponse json(const std::string& json_body) {
        return ok(json_body, "application/json");
    }

    static HttpResponse redirect(const std::string& url) {
        HttpResponse r;
        r.status = 302;
        r.status_text = "Found";
        r.headers["Location"] = url;
        return r;
    }

    static HttpResponse error(int code, const std::string& msg) {
        HttpResponse r;
        r.status = code;
        r.status_text = msg;
        r.body = "{\"error\":\"" + msg + "\"}";
        r.headers["Content-Type"] = "application/json";
        return r;
    }

    void set_cookie(const std::string& name, const std::string& value,
                    int max_age = 0, const std::string& path = "/") {
        std::string cookie = name + "=" + value + "; Path=" + path;
        if (max_age > 0)
            cookie += "; Max-Age=" + std::to_string(max_age);
        headers["Set-Cookie"] = cookie;
    }

    std::string serialize() const {
        std::ostringstream oss;
        oss << "HTTP/1.1 " << status << " " << status_text << "\r\n";
        for (auto& [k, v] : headers) {
            oss << k << ": " << v << "\r\n";
        }
        oss << "Content-Length: " << body.size() << "\r\n";
        oss << "\r\n";
        oss << body;
        return oss.str();
    }
};

// ==================== JSON 工具 ====================

inline std::string json_escape(const std::string& s) {
    std::string r;
    r.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '"':  r += "\\\""; break;
            case '\\': r += "\\\\"; break;
            case '\n': r += "\\n"; break;
            case '\r': r += "\\r"; break;
            case '\t': r += "\\t"; break;
            default: r += c;
        }
    }
    return r;
}

// ==================== Multipart 解析器 ====================

struct MultipartFile {
    std::string filename;
    std::string content_type;
    std::string data;
};

/**
 * 解析 multipart/form-data 请求体
 *
 * @param body      原始请求体
 * @param boundary  分隔符（从 Content-Type 头中获取）
 * @return          解析出的文件列表
 *
 * multipart/form-data 格式：
 *   --boundary\r\n
 *   Content-Disposition: form-data; name="file"; filename="photo.jpg"\r\n
 *   Content-Type: image/jpeg\r\n
 *   \r\n
 *   [文件二进制数据]
 *   \r\n
 *   --boundary--\r\n
 */
inline std::vector<MultipartFile> parse_multipart(const std::string& body,
                                                   const std::string& boundary) {
    std::vector<MultipartFile> files;
    std::string delimiter = "--" + boundary;
    std::string end_delimiter = delimiter + "--";

    size_t pos = 0;
    while (pos < body.size()) {
        // 找到下一个 delimiter
        size_t start = body.find(delimiter, pos);
        if (start == std::string::npos) break;

        // 跳过 delimiter 和 \r\n
        start = body.find("\r\n", start);
        if (start == std::string::npos) break;
        start += 2;

        // 找到 header 和 body 的分界（\r\n\r\n）
        size_t header_end = body.find("\r\n\r\n", start);
        if (header_end == std::string::npos) break;

        std::string headers = body.substr(start, header_end - start);
        size_t data_start = header_end + 4;

        // 找到下一个 delimiter 的位置（文件数据结束）
        size_t data_end = body.find(delimiter, data_start);
        if (data_end == std::string::npos) break;

        // 去掉末尾的 \r\n
        std::string file_data = body.substr(data_start, data_end - data_start - 2);

        // 解析 Content-Disposition 头
        MultipartFile file;
        file.data = file_data;

        // 提取 filename
        size_t fn_pos = headers.find("filename=\"");
        if (fn_pos != std::string::npos) {
            fn_pos += 10;
            size_t fn_end = headers.find("\"", fn_pos);
            file.filename = headers.substr(fn_pos, fn_end - fn_pos);
        }

        // 提取 Content-Type
        size_t ct_pos = headers.find("Content-Type:");
        if (ct_pos != std::string::npos) {
            ct_pos += 13;
            while (ct_pos < headers.size() && headers[ct_pos] == ' ') ct_pos++;
            size_t ct_end = headers.find("\r\n", ct_pos);
            if (ct_end == std::string::npos) ct_end = headers.size();
            file.content_type = headers.substr(ct_pos, ct_end - ct_pos);
        }

        if (!file.filename.empty()) {
            files.push_back(std::move(file));
        }

        pos = data_end;
    }

    return files;
}

// 从 Content-Type 头中提取 boundary
inline std::string extract_boundary(const std::string& content_type) {
    size_t pos = content_type.find("boundary=");
    if (pos == std::string::npos) return "";
    pos += 9;
    // boundary 可能被引号包裹
    if (pos < content_type.size() && content_type[pos] == '"') {
        pos++;
        size_t end = content_type.find('"', pos);
        return content_type.substr(pos, end - pos);
    }
    size_t end = content_type.find(';', pos);
    if (end == std::string::npos) end = content_type.size();
    return content_type.substr(pos, end - pos);
}
