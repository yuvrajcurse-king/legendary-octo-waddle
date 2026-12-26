#include <cstdio>
#include "reports/system_report.h"
int main() {
    using namespace quadrest::report;
    const std::vector<Row> r{{"S", "a\"b", "=1<2"}};
    const bool ok = render(r, Format::Json).find("a\\\"b") != std::string::npos && render(r, Format::Csv).find("\"'=1<2\"") != std::string::npos
        && render(r, Format::Html).find("=1&lt;2") != std::string::npos && render(r, Format::Txt).find("[S]") != std::string::npos;
    std::puts(ok ? "report OK" : "report FAILED");
    return ok ? 0 : 1;
}
