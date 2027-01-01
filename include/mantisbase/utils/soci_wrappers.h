/**
 * @file soci_wrappers.h
 * @brief SOCI database wrapper utilities.
 *
 * Provides conversion functions between JSON objects and SOCI database
 * value types for seamless data binding and retrieval.
 */

#ifndef MANTISAPP_SOCI_WRAPPERS_H
#define MANTISAPP_SOCI_WRAPPERS_H

#include "utils.h"
#include "field_crypto.h"
#include "../mantisbase.h"
#include "mantisbase/core/models/entity_schema_field.h"
#include "mantisbase/core/models/int_precision.h"
#include "mantisbase/core/exceptions.h"
#include "soci/values.h"

namespace mb {
    /**
     * @brief Calls `soci::values::clean_up()` when the bound values leave scope.
     *
     * `soci::values` does not free `set()` allocations in its destructor. A
     * statement only cleans them after a successful bind, so early returns and
     * thrown errors would otherwise leak. `clean_up()` is idempotent.
     */
    class SociValuesCleaner {
    public:
        explicit SociValuesCleaner(soci::values &values) noexcept : values_(&values) {}
        SociValuesCleaner(const SociValuesCleaner &) = delete;
        SociValuesCleaner &operator=(const SociValuesCleaner &) = delete;
        ~SociValuesCleaner() {
            if (values_ != nullptr) values_->clean_up();
        }

    private:
        soci::values *values_;
    };

    /**
     * @brief Bind a JSON entity payload to SOCI values using field metadata.
     * @param entity Record JSON keyed by field name.
     * @param fields Schema field array (`name`, `type`, constraints, …).
     * @param allow_dev_key When true, secret encryption may use the local-dev key fallback.
     * @throws std::invalid_argument if `fields` is not an array.
     * @throws MbException (400) if a value cannot be bound, such as an invalid date.
     */
    MANTISBASE_API inline soci::values json2SociValue(const json &entity, const json &fields,
                                                      const bool allow_dev_key = false) {
        if (!fields.is_array()) throw std::invalid_argument("Fields must be an array");

        soci::values vals;
        try {
            // Bind parameters dynamically
            for (const auto &field: fields) {
                const auto field_name = field.at("name").get<std::string>();

                if (field_name == "id" || field_name == "created" || field_name == "updated") {
                    continue;
                }
                // Skip fields that are not in the JSON object
                if (!entity.contains(field_name)) continue;

                const auto field_type = field.at("type").get<std::string>();
                const bool password_field = isPasswordField(field);
                const bool secret_field = isSecretField(field);

                // Hash password fields and encrypt secret fields before binding.
                // Null or empty clears the stored value (OAuth-only users, optional secrets).
                if (password_field || secret_field) {
                    if (entity[field_name].is_null() ||
                        (entity[field_name].is_string() && entity[field_name].get<std::string>().empty())) {
                        std::optional<int> val;
                        vals.set(field_name, val, soci::i_null);
                        continue;
                    }
                    if (!entity[field_name].is_string()) {
                        throw MbException(400, std::format("Field `{}` must be a string.", field_name));
                    }
                    const auto raw = entity.at(field_name).get<std::string>();
                    if (password_field) {
                        vals.set(field_name, hashPasswordField(raw));
                    } else {
                        vals.set(field_name, encryptSecretField(raw, allow_dev_key));
                    }
                    continue;
                }

                // If the value is null, set i_null and continue
                if (entity[field_name].is_null()) {
                    std::optional<int> val; // Set to optional, no value is set in db
                    vals.set(field_name, val, soci::i_null);
                    continue;
                }

                // For non-null values, set the value accordingly
                if (field_type == "string" ||
                    (MbEntitySchemaField::isFileField(field) && !MbEntitySchemaField::allowsMultipleFiles(field))) {
                    if (MbEntitySchemaField::isFileField(field) && !entity[field_name].is_string()) {
                        throw MbException(400, std::format("Field `{}` must be a filename string.", field_name));
                    }
                    vals.set(field_name, entity.value(field_name, ""));
                } else if (MbEntitySchemaField::allowsMultipleFiles(field)) {
                    if (!entity[field_name].is_array()) {
                        throw MbException(400, std::format("Field `{}` must be an array of filenames.", field_name));
                    }
                    vals.set(field_name, entity.value(field_name, json::array()));
                } else if (field_type == "double") {
                    vals.set(field_name, entity.value(field_name, 0.0));
                } else if (field_type == "date") {
                    if (!entity[field_name].is_string()) {
                        throw MbException(400, std::format("Field `{}` must be a date/time string.", field_name));
                    }
                    auto dt_str = entity.value(field_name, "");
                    if (dt_str.empty()) {
                        vals.set(field_name, 0, soci::i_null);
                    } else {
                        // Same parser as filters, so a written value matches its own filter.
                        try {
                            vals.set(field_name, parseEntityDateTime(dt_str));
                        } catch (const MbException &) {
                            throw MbException(400, std::format(
                                "Invalid date/time value for field `{}`. Expected `YYYY-MM-DD` or `YYYY-MM-DD HH:MM:SS`.",
                                field_name));
                        }
                    }
                } else if (field_type == "int") {
                    bindIntFieldValue(vals, field_name, entity.at(field_name), intPrecisionFromField(field));
                } else if (field_type == "json") {
                    vals.set(field_name, entity.value(field_name, json::object()));
                } else if (field_type == "bool") {
                    vals.set(field_name, entity.value(field_name, false));
                }
            }
        } catch (...) {
            vals.clean_up();
            throw;
        }

        return vals;
    }

    /** Resolve int precision for a column by matching field name in schema metadata. */
    MANTISBASE_API inline MbIntPrecision getColumnIntPrecision(const std::string &column_name, const std::vector<json> &fields) {
        for (const auto &field: fields) {
            if (field.value("name", "") == column_name) {
                return intPrecisionFromField(field);
            }
        }
        return defaultIntPrecision();
    }

    /** Look up declared field `type` string for a column name. @throws on unknown column. */
    MANTISBASE_API inline std::string getColumnType(const std::string &column_name, const std::vector<json> &fields) {
        if (column_name.empty()) throw std::invalid_argument("Column name can't be empty!");

        for (const auto &field: fields) {
            if (field.value("name", "") == column_name)
                return field.at("type").get<std::string>();
        }

        throw std::runtime_error("No field type found matching column `" + column_name + "'");
    }

    /** Look up the schema field JSON for a column name. @throws on unknown column. */
    MANTISBASE_API inline const json &getColumnField(const std::string &column_name, const std::vector<json> &fields) {
        if (column_name.empty()) throw std::invalid_argument("Column name can't be empty!");

        for (const auto &field: fields) {
            if (field.value("name", "") == column_name)
                return field;
        }

        throw std::runtime_error("No field type found matching column `" + column_name + "'");
    }

    /**
     * @brief Convert a SOCI result row to JSON using SOCI column metadata.
     *
     * Used for view entities that have no stored field schema.
     */
    MANTISBASE_API inline json sociRow2Json(const std::string &db_type, const soci::row &row) {
        json res_json;
        for (size_t i = 0; i < row.size(); i++) {
            const auto colName = row.get_properties(i).get_name();
            if (row.get_indicator(i) == soci::i_null) {
                res_json[colName] = nullptr;
                continue;
            }

            switch (row.get_properties(i).get_data_type()) {
                case soci::dt_string:
                    res_json[colName] = row.get<std::string>(i, "");
                    break;
                case soci::dt_double:
                    res_json[colName] = row.get<double>(i);
                    break;
                case soci::dt_integer:
                    res_json[colName] = row.get<int>(i);
                    break;
                case soci::dt_long_long:
                    res_json[colName] = row.get<long long>(i);
                    break;
                case soci::dt_unsigned_long_long:
                    res_json[colName] = row.get<unsigned long long>(i);
                    break;
                case soci::dt_date:
                    res_json[colName] = mb::dbDateToString(db_type, row, i);
                    break;
                default:
                    res_json[colName] = row.get<std::string>(i, "");
                    break;
            }
        }
        return res_json;
    }

    /**
     * @brief Convert a SOCI result row to JSON using entity field metadata.
     *
     * Password hashes and secret ciphertext stay on the JSON object until
     * `MbEntity::redactSensitiveFields` omits or masks them for the caller.
     *
     * @param db_type Active database type string (affects date formatting).
     * @param row SOCI row from a SELECT.
     * @param entity_fields Schema fields array for type lookup.
     */
    MANTISBASE_API inline json sociRow2Json(const std::string& db_type, const soci::row &row, const std::vector<json> &entity_fields) {
        // Views (and other field-less sources) fall back to SOCI metadata.
        if (entity_fields.empty())
            return sociRow2Json(db_type, row);

        // Build response json object
        json res_json;
        for (size_t i = 0; i < row.size(); i++) {
            const auto colName = row.get_properties(i).get_name();
            const auto &colField = getColumnField(colName, entity_fields);
            const auto colType = colField.at("type").get<std::string>();

            // Check column type is valid type. Legacy `files` is accepted so
            // rows can still be read before the stored schema is rewritten.
            if (colType.empty() ||
                (!MbEntitySchemaField::isValidFieldType(colType) && colType != "files"))
            {
                // Throw an error for unknown types
                throw std::runtime_error(std::format("Unknown column type `{}` for column `{}`", colType, colName));
            }

            // Handle null values immediately
            if (row.get_indicator(i) == soci::i_null) {
                // Handle null value in JSON
                res_json[colName] = nullptr;
                continue;
            }

            // Handle type conversions
            if (colType == "string") {
                res_json[colName] = row.get<std::string>(i, "");
            } else if (colType == "double") {
                res_json[colName] = row.get<double>(i);
            } else if (colType == "date") {
                res_json[colName] = mb::dbDateToString(db_type, row, i);
            } else if (colType == "int") {
                res_json[colName] = readIntFieldValue(row, i, getColumnIntPrecision(colName, entity_fields));
            } else if (colType == "json" || colType == "list") {
                res_json[colName] = row.get<json>(i);
            } else if (colType == "bool") {
                res_json[colName] = row.get<bool>(i);
            } else if (colType == "file" || colType == "files") {
                if (MbEntitySchemaField::allowsMultipleFiles(colField)) {
                    try {
                        auto parsed = row.get<json>(i);
                        if (parsed.is_string())
                            parsed = json::array({parsed});
                        else if (!parsed.is_array() && !parsed.is_null())
                            parsed = json::array({parsed});
                        res_json[colName] = std::move(parsed);
                    } catch (const std::exception &) {
                        res_json[colName] = json::array({row.get<std::string>(i, "")});
                    }
                } else {
                    res_json[colName] = row.get<std::string>(i);
                }
            } else if (colType == "password" || colType == "secret") {
                res_json[colName] = row.get<std::string>(i, "");
            }
        }

        return res_json;
    }
}

#endif //MANTISAPP_SOCI_WRAPPERS_H
