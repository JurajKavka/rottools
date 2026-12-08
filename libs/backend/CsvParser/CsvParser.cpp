#include "CsvParser.h"

#include <algorithm>
#include <utility>

CsvLineEnding DefaultCsvLineEnding() {
#ifdef _WIN32
    return CsvLineEnding::CrLf;
#else
    return CsvLineEnding::Lf;
#endif
}

CsvLineEnding DetectCsvLineEnding(std::string_view text) {
    bool inQuotes = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (inQuotes) {
            if (c == '"') {
                if (i + 1 < text.size() && text[i + 1] == '"') {
                    ++i;
                } else {
                    inQuotes = false;
                }
            }
        } else if (c == '"') {
            inQuotes = true;
        } else if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') {
            return CsvLineEnding::CrLf;
        } else if (c == '\n') {
            return CsvLineEnding::Lf;
        }
    }
    return DefaultCsvLineEnding();
}

std::string SerializeCsv(const std::vector<std::vector<std::string>>& rows, const CsvSerializeOptions& options) {
    std::string output;
    output.reserve(rows.size() * 32);
    const std::string_view eol = options.lineEnding == CsvLineEnding::CrLf ? "\r\n" : "\n";

    for (const auto& row : rows) {
        for (std::size_t col = 0; col < row.size(); ++col) {
            if (col > 0) {
                output.push_back(options.delimiter);
            }
            const std::string& field = row[col];
            const bool needsQuoting = options.alwaysQuote || field.find(options.delimiter) != std::string::npos ||
                                      field.find('"') != std::string::npos || field.find('\n') != std::string::npos ||
                                      field.find('\r') != std::string::npos;
            if (needsQuoting) {
                output.push_back('"');
                for (const char c : field) {
                    if (c == '"') {
                        output.append("\"\"");
                    } else {
                        output.push_back(c);
                    }
                }
                output.push_back('"');
            } else {
                output.append(field);
            }
        }
        output.append(eol);
    }
    return output;
}

std::string SerializeCsv(const CsvResult& csv, const CsvSerializeOptions& options) {
    return SerializeCsv(csv.rows, options);
}

CsvParser::CsvParser(OnSuccessCallback onSuccess, OnErrorCallback onError)
    : CsvParser({}, std::move(onSuccess), std::move(onError)) {}

CsvParser::CsvParser(const Options& options, OnSuccessCallback onSuccess, OnErrorCallback onError)
    : m_options(options), m_onSuccess(std::move(onSuccess)), m_onError(std::move(onError)) {}

void CsvParser::Parse(std::string_view text) const {
    CsvResult result;
    const auto ReportError = [this, &result](CsvError::Code code) { m_onError({code, result.rows.size() + 1}); };

    std::vector<std::string> row;
    std::string field;
    enum class State { Start, Unquoted, Quoted, Closed };
    State state = State::Start;
    bool pending = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        pending = true;
        if (state == State::Quoted) {
            // Inside a quoted field, delimiters and newlines are part of the field value.
            if (c == '"') {
                if (i + 1 < text.size() && text[i + 1] == '"') {
                    field += '"';
                    ++i;
                } else {
                    state = State::Closed;
                }
            } else {
                field += c;
            }
        } else if (c == m_options.delimiter || c == '\n' || (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n')) {
            row.push_back(std::move(field));
            result.columnCount = std::max(result.columnCount, row.size());
            if (m_options.limitForDisplay &&
                (result.columnCount > m_options.maxColumns || result.rows.size() >= m_options.maxRows ||
                 result.rows.size() + 1 > m_options.maxCells / result.columnCount)) {
                ReportError(CsvError::Code::DisplayLimitExceeded);
                return;
            }
            field.clear();
            state = State::Start;
            if (c != m_options.delimiter) {
                if (c == '\r') {
                    ++i;
                }
                result.rows.push_back(std::move(row));
                row.clear();
                row.reserve(result.columnCount);
                pending = false;
            }
        } else if (state == State::Start && c == '"') {
            state = State::Quoted;
        } else if (state == State::Closed || c == '"' || c == '\r') {
            ReportError(CsvError::Code::InvalidSyntax);
            return;
        } else {
            field += c;
            state = State::Unquoted;
        }
    }
    if (state == State::Quoted) {
        // The input ended before the field's closing quote. Report the one-based
        // record number and skip appending the incomplete record.
        ReportError(CsvError::Code::InvalidSyntax);
        return;
    }
    if (pending) {
        row.push_back(std::move(field));
        result.columnCount = std::max(result.columnCount, row.size());
        if (m_options.limitForDisplay &&
            (result.columnCount > m_options.maxColumns || result.rows.size() >= m_options.maxRows ||
             result.rows.size() + 1 > m_options.maxCells / result.columnCount)) {
            ReportError(CsvError::Code::DisplayLimitExceeded);
            return;
        }
        result.rows.push_back(std::move(row));
    }
    m_onSuccess(result);
}
