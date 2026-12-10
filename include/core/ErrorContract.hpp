#pragma once

#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace core {

enum class ErrorCode {
    CLI_INVALID_ARGS,
    IO_FILE_OPEN,
    IO_FILE_READ,
    IO_EXPORT_FAILED,
    JSON_SYNTAX_ERROR,
    JSON_DEPTH_EXCEEDED,
    SCHEMA_MISSING_FIELD,
    SCHEMA_TYPE_MISMATCH,
    VALIDATION_INVALID_CHIP,
    VALIDATION_INVALID_BLOCK,
    VALIDATION_INVALID_NET,
    VALIDATION_INVALID_GA_CONFIG,
    VALIDATION_INFEASIBLE_DESIGN,
    VERIFIER_TOPOLOGY_INVALID,
    INTERNAL_ERROR
};

inline const char* error_code_to_string(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::CLI_INVALID_ARGS:            return "CLI_INVALID_ARGS";
        case ErrorCode::IO_FILE_OPEN:                return "IO_FILE_OPEN";
        case ErrorCode::IO_FILE_READ:                return "IO_FILE_READ";
        case ErrorCode::IO_EXPORT_FAILED:            return "IO_EXPORT_FAILED";
        case ErrorCode::JSON_SYNTAX_ERROR:           return "JSON_SYNTAX_ERROR";
        case ErrorCode::JSON_DEPTH_EXCEEDED:         return "JSON_DEPTH_EXCEEDED";
        case ErrorCode::SCHEMA_MISSING_FIELD:        return "SCHEMA_MISSING_FIELD";
        case ErrorCode::SCHEMA_TYPE_MISMATCH:        return "SCHEMA_TYPE_MISMATCH";
        case ErrorCode::VALIDATION_INVALID_CHIP:     return "VALIDATION_INVALID_CHIP";
        case ErrorCode::VALIDATION_INVALID_BLOCK:    return "VALIDATION_INVALID_BLOCK";
        case ErrorCode::VALIDATION_INVALID_NET:      return "VALIDATION_INVALID_NET";
        case ErrorCode::VALIDATION_INVALID_GA_CONFIG:return "VALIDATION_INVALID_GA_CONFIG";
        case ErrorCode::VALIDATION_INFEASIBLE_DESIGN:return "VALIDATION_INFEASIBLE_DESIGN";
        case ErrorCode::VERIFIER_TOPOLOGY_INVALID:   return "VERIFIER_TOPOLOGY_INVALID";
        case ErrorCode::INTERNAL_ERROR:              return "INTERNAL_ERROR";
    }
    return "INTERNAL_ERROR";
}

// Структурированное описание ошибки для CLI и JSON-вывода
struct CadError {
    ErrorCode code = ErrorCode::INTERNAL_ERROR;
    std::string stage = "internal";
    std::string field;
    std::string message;

    std::string to_terminal_string() const {
        std::ostringstream oss;
        oss << "[ERROR] [" << error_code_to_string(code) << "] (stage=" << stage;
        if (!field.empty()) {
            oss << ", field=" << field;
        }
        oss << "): ";
        for (unsigned char ch : message) {
            if (ch < 0x20 || ch == 0x7f) {
                constexpr char hex[] = "0123456789abcdef";
                oss << "\\x" << hex[ch >> 4] << hex[ch & 0xf];
            } else {
                oss << static_cast<char>(ch);
            }
        }
        return oss.str();
    }
};

class CadException : public std::runtime_error {
public:
    explicit CadException(CadError err)
        : std::runtime_error(err.message), errors_{std::move(err)} {}

    CadException(ErrorCode code, std::string stage, std::string field, std::string message)
        : CadException(CadError{code, std::move(stage), std::move(field), std::move(message)}) {}

    explicit CadException(std::vector<CadError> errors)
        : std::runtime_error(errors.at(0).message), errors_(std::move(errors)) {}

    const CadError& error() const noexcept { return errors_.front(); }
    const std::vector<CadError>& errors() const noexcept { return errors_; }

private:
    std::vector<CadError> errors_;
};

} // namespace core
