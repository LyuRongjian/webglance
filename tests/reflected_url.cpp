#include "../src/js/reflected_url.h"

#include <lexbor/core/lexbor.h>
#include <cstdlib>
#include <iostream>

static int allocations_until_failure;
static int allocation_count;
static bool fail_allocation() { ++allocation_count; return --allocations_until_failure == 0; }
static void* test_malloc(size_t size) { return fail_allocation() ? nullptr : std::malloc(size); }
static void* test_calloc(size_t count, size_t size) { return fail_allocation() ? nullptr : std::calloc(count, size); }
static void* test_realloc(void* ptr, size_t size) { return fail_allocation() ? nullptr : std::realloc(ptr, size); }

int main()
{
    const std::string base = "https://example.test/dir/page.html?old#fragment";
    struct Case { std::string input, expected; };
    const Case cases[] = {
        {std::string("\0", 1), "https://example.test/dir/page.html?old"},
        {std::string("\0\1 \t\n\r\37 ", 8), "https://example.test/dir/page.html?old"},
        {std::string("a\0b", 3), "https://example.test/dir/a%00b"},
        {"a\tb\nc\rd", "https://example.test/dir/abcd"},
        {"../a b?q=a b#c d", "https://example.test/a%20b?q=a%20b#c%20d"},
        {"?new", "https://example.test/dir/page.html?new"},
        {"//EXAMPLE.test:443/x", "https://example.test/x"},
    };
    for(const auto& item : cases)
    {
        std::string result;
        if(resolve_reflected_url(base, item.input, result) != reflected_url_status::ok || result != item.expected)
        {
            std::cerr << "URL resolution failed: " << result << " expected " << item.expected << '\n';
            return 1;
        }
    }
    std::string result;
    if(resolve_reflected_url(base, "http://[invalid", result) != reflected_url_status::invalid) return 1;
    const Case origins[] = {
        {"http://USER:PASS@EXAMPLE.test:80/path?query", "http://example.test"},
        {"https://example.test:443/path", "https://example.test"},
        {"http://élève.web-platform.test:8001/path", "http://xn--lve-6lad.web-platform.test:8001"},
        {"http://[::1]:8001/path", "http://[::1]:8001"}
    };
    for(const auto& item : origins)
    {
        if(serialize_http_origin(item.input, result) != reflected_url_status::ok || result != item.expected)
        {
            std::cerr << "Origin serialization failed: " << result << " expected " << item.expected << '\n';
            return 1;
        }
    }
    if(serialize_http_origin("http://[invalid", result) != reflected_url_status::invalid ||
       serialize_http_origin("data:text/plain,abc", result) != reflected_url_status::invalid) return 1;
    struct AllocationCase { std::string base, input; };
    const AllocationCase allocation_cases[] = {
        {base, "a\tb/../c"},
        {base, "https://你好.test/path"},
        {"https://你好.test/base", "relative"}
    };
    for(const auto& item : allocation_cases)
    {
        bool reached_success = false;
        for(int fail_at = 1; fail_at < 100; ++fail_at)
        {
            allocations_until_failure = fail_at;
            allocation_count = 0;
            lexbor_memory_setup(test_malloc, test_realloc, test_calloc, std::free);
            auto status = resolve_reflected_url(item.base, item.input, result);
            lexbor_memory_setup(std::malloc, std::realloc, std::calloc, std::free);
            if(allocation_count < fail_at)
            {
                if(status != reflected_url_status::ok) return 1;
                reached_success = true;
                break;
            }
            if(status != reflected_url_status::out_of_memory)
            {
                std::cerr << "Allocation failure " << fail_at << " was not reported as OOM\n";
                return 1;
            }
        }
        if(!reached_success) return 1;
    }
    std::cout << "REFLECTED_URL_OK\n";
}
