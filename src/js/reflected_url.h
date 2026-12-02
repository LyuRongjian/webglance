#pragma once

#include <new>
#include <stdexcept>
#include <string>
#include <lexbor/url/url.h>

enum class reflected_url_status { ok, invalid, out_of_memory, error };

inline bool reflected_url_allocation_failure(lxb_status_t status)
{
    return status == LXB_STATUS_ERROR_MEMORY_ALLOCATION || status == LXB_STATUS_ERROR_OBJECT_IS_NULL;
}

inline reflected_url_status resolve_reflected_url(const std::string& base, const std::string& input,
                                                   std::string& output)
{
    lexbor_mraw_t* memory = lexbor_mraw_create();
    if(!memory) return reflected_url_status::out_of_memory;
    lxb_status_t status = lexbor_mraw_init(memory, 4096);
    if(status != LXB_STATUS_OK)
    {
        lexbor_mraw_destroy(memory, true);
        return reflected_url_status::out_of_memory;
    }
    lxb_url_parser_t parser{};
    status = lxb_url_parser_init(&parser, memory);
    if(status != LXB_STATUS_OK)
    {
        lexbor_mraw_destroy(memory, true);
        return status == LXB_STATUS_ERROR_MEMORY_ALLOCATION
            ? reflected_url_status::out_of_memory : reflected_url_status::error;
    }
    status = lxb_url_parse_basic(&parser, nullptr, nullptr,
        reinterpret_cast<const lxb_char_t*>(base.data()), base.size(),
        LXB_URL_STATE__UNDEF, LXB_ENCODING_AUTO);
    lxb_url_t* base_url = status == LXB_STATUS_OK ? lxb_url_get(&parser) : nullptr;
    if(reflected_url_allocation_failure(status))
    {
        lxb_url_parser_destroy(&parser, false);
        lexbor_mraw_destroy(memory, true);
        return reflected_url_status::out_of_memory;
    }
    lxb_url_parser_clean(&parser);
    status = lxb_url_parse_basic(&parser, nullptr, base_url,
        reinterpret_cast<const lxb_char_t*>(input.data()), input.size(),
        LXB_URL_STATE__UNDEF, LXB_ENCODING_AUTO);
    reflected_url_status result = status == LXB_STATUS_OK ? reflected_url_status::ok :
        reflected_url_allocation_failure(status) ? reflected_url_status::out_of_memory :
        reflected_url_status::invalid;
    output.clear();
    if(result == reflected_url_status::ok)
    {
        status = lxb_url_serialize(lxb_url_get(&parser), [](const lxb_char_t* data, size_t len, void* ctx) -> lxb_status_t {
            try { static_cast<std::string*>(ctx)->append(reinterpret_cast<const char*>(data), len); }
            catch(const std::bad_alloc&) { return LXB_STATUS_ERROR_MEMORY_ALLOCATION; }
            catch(const std::length_error&) { return LXB_STATUS_ERROR_OVERFLOW; }
            return LXB_STATUS_OK;
        }, &output, false);
        if(status != LXB_STATUS_OK)
            result = status == LXB_STATUS_ERROR_MEMORY_ALLOCATION
                ? reflected_url_status::out_of_memory : reflected_url_status::error;
    }
    lxb_url_parser_destroy(&parser, false);
    lexbor_mraw_destroy(memory, true);
    return result;
}

inline reflected_url_status serialize_http_origin(const std::string& url, std::string& output)
{
    std::string normalized;
    reflected_url_status status = resolve_reflected_url(url, url, normalized);
    if(status != reflected_url_status::ok) return status;
    size_t scheme = normalized.find("://");
    if(scheme == std::string::npos ||
       (normalized.compare(0, scheme, "http") != 0 && normalized.compare(0, scheme, "https") != 0))
        return reflected_url_status::invalid;
    size_t authority = scheme + 3;
    size_t end = normalized.find_first_of("/?#", authority);
    if(end == std::string::npos) end = normalized.size();
    size_t at = normalized.rfind('@', end);
    if(at != std::string::npos && at >= authority) authority = at + 1;
    output = normalized.substr(0, scheme + 3) + normalized.substr(authority, end - authority);
    return reflected_url_status::ok;
}
