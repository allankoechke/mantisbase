#include "../../../include/mantisbase/core/models/entity.h"
#include "../../../include/mantisbase/core/models/entity_schema_field.h"
#include "../../../include/mantisbase/core/models/validators.h"
#include "../../../include/mantisbase/core/exceptions.h"
#include "../../../include/mantisbase/utils/utils.h"

#include <format>
#include <string>
#include <vector>

namespace mb {
    namespace {
        // REST and in-process batch helpers share MAX_BATCH_SIZE and reject file fields.
        json requireBatchArray(const json &items, const char *what) {
            if (!items.is_array()) {
                throw MbException(400, std::format("Batch {} body must be a JSON array.", what));
            }
            if (items.empty()) {
                throw MbException(400, "Batch body cannot be empty.");
            }
            if (static_cast<int>(items.size()) > MAX_BATCH_SIZE) {
                throw MbException(400, std::format("Batch size exceeds {} records.", MAX_BATCH_SIZE));
            }
            return items;
        }

        void rejectBatchFileFields(const MbEntity &entity, const json &item) {
            if (!item.is_object()) {
                return;
            }
            for (const auto &field: entity.fields()) {
                if (!MbEntitySchemaField::isFileField(field)) {
                    continue;
                }
                const auto name = field.value("name", "");
                if (!name.empty() && item.contains(name)) {
                    throw MbException(400, "Batch endpoints do not accept file fields.");
                }
            }
        }

        json batchSummary(json items) {
            int ok = 0;
            int failed = 0;
            for (const auto &item: items) {
                const int status = item.value("status", 500);
                if (status >= 200 && status < 300) {
                    ++ok;
                } else {
                    ++failed;
                }
            }
            return {{"items", std::move(items)}, {"ok", ok}, {"failed", failed}};
        }
    } // namespace

    json MbEntity::createMany(const json &records) const {
        const auto items = requireBatchArray(records, "create");
        for (const auto &item: items) {
            if (!item.is_object()) {
                throw MbException(400, "Each batch create item must be an object.");
            }
            rejectBatchFileFields(*this, item);
            if (const auto &val_err = MbValidators::validateRequestBody(*this, item); val_err.has_value()) {
                throw MbException(400, val_err.value());
            }
        }

        json results = json::array();
        for (const auto &item: items) {
            try {
                auto record = create(item);
                omitHiddenFields(record);
                results.push_back({{"status", 201}, {"data", record}, {"error", ""}});
            } catch (const MbException &e) {
                results.push_back({{"status", e.code()}, {"data", json::object()}, {"error", e.what()}});
            }
        }
        return batchSummary(std::move(results));
    }

    json MbEntity::updateMany(const json &records) const {
        const auto items = requireBatchArray(records, "update");
        for (const auto &item: items) {
            if (!item.is_object() || !item.contains("id") || !item["id"].is_string() ||
                trim(item["id"].get<std::string>()).empty()) {
                throw MbException(400, "Each batch update item must include a string `id`.");
            }
            rejectBatchFileFields(*this, item);
            json patch = item;
            patch.erase("id");
            if (const auto &val_err = MbValidators::validateUpdateRequestBody(*this, patch); val_err.has_value()) {
                throw MbException(400, val_err.value());
            }
        }

        json results = json::array();
        for (const auto &item: items) {
            const auto entity_id = trim(item["id"].get<std::string>());
            json patch = item;
            patch.erase("id");
            try {
                auto record = update(entity_id, patch);
                omitHiddenFields(record);
                results.push_back({{"status", 200}, {"data", record}, {"error", ""}});
            } catch (const MbException &e) {
                results.push_back(
                    {{"status", e.code()}, {"data", json::object()}, {"error", e.what()}, {"id", entity_id}});
            }
        }
        return batchSummary(std::move(results));
    }

    json MbEntity::removeMany(const json &ids) const {
        const auto items = requireBatchArray(ids, "delete");
        std::vector<std::string> entity_ids;
        entity_ids.reserve(items.size());
        for (const auto &item: items) {
            std::string entity_id;
            if (item.is_string()) {
                entity_id = trim(item.get<std::string>());
            } else if (item.is_object() && item.contains("id") && item["id"].is_string()) {
                entity_id = trim(item["id"].get<std::string>());
            }
            if (entity_id.empty()) {
                throw MbException(400, "Each batch delete item must be an id string or `{id}` object.");
            }
            entity_ids.push_back(entity_id);
        }

        json results = json::array();
        for (const auto &entity_id: entity_ids) {
            try {
                remove(entity_id);
                results.push_back({{"status", 204}, {"id", entity_id}, {"error", ""}});
            } catch (const MbException &e) {
                results.push_back({{"status", e.code()}, {"id", entity_id}, {"error", e.what()}});
            }
        }
        return batchSummary(std::move(results));
    }
} // namespace mb
