//
// Created by codeart on 12/11/2025.
//

#include "../../../include/mantisbase/core/models/entity_schema.h"
#include "../../../include/mantisbase/core/models/entity_schema_field.h"

namespace mb {
    const std::vector<MbEntitySchemaField> &MbEntitySchema::defaultBaseFieldsSchema() {
        static const std::vector _base_field_schema = {
            MbEntitySchemaField{
                {
                    {"name", "id"},
                    {"type", "string"},
                    {"required", true},
                    {"primary_key", true},
                    {"system", true},
                    {"unique", false},
                    {
                        "constraints", {
                            {"min-value", 6},
                            {"max_value", nullptr},
                            {"validator", "@password"},
                            {"default_value", nullptr},
                        }
                    },
                }
            },
            MbEntitySchemaField{
                {
                    {"name", "created"},
                    {"type", "date"},
                    {"required", true},
                    {"primary_key", false},
                    {"system", true},
                    {"unique", false},
                    {
                        "constraints", {
                            {"min-value", nullptr},
                            {"max_value", nullptr},
                            {"validator", nullptr},
                            {"default_value", nullptr},
                        }
                    },
                }
            },
            MbEntitySchemaField{
                {
                    {"name", "updated"},
                    {"type", "date"},
                    {"required", true},
                    {"primary_key", false},
                    {"system", true},
                    {"unique", false},
                    {
                        "constraints", {
                            {"min-value", nullptr},
                            {"max_value", nullptr},
                            {"validator", nullptr},
                            {"default_value", nullptr},
                        }
                    },
                }
            }
        };
        return _base_field_schema;
    }

    const std::vector<MbEntitySchemaField> &MbEntitySchema::defaultAuthFieldsSchema() {
        static const std::vector _auth_field_schema = {
            MbEntitySchemaField{
                    {
                        {"name", "id"},
                        {"type", "string"},
                        {"required", true},
                        {"primary_key", true},
                        {"system", true},
                        {"unique", false},
                        {
                            "constraints", {
                                {"min-value", 6},
                                {"max_value", nullptr},
                                {"validator", "@password"},
                                {"default_value", nullptr},
                            }
                        },
                    }
            },
            MbEntitySchemaField{
                    {
                        {"name", "created"},
                        {"type", "date"},
                        {"required", true},
                        {"primary_key", false},
                        {"system", true},
                        {"unique", false},
                        {
                            "constraints", {
                                {"min-value", nullptr},
                                {"max_value", nullptr},
                                {"validator", nullptr},
                                {"default_value", nullptr},
                            }
                        },
                    }
            },
            MbEntitySchemaField{
                    {
                        {"name", "updated"},
                        {"type", "date"},
                        {"required", true},
                        {"primary_key", false},
                        {"system", true},
                        {"unique", false},
                        {
                            "constraints", {
                                {"min-value", nullptr},
                                {"max_value", nullptr},
                                {"validator", nullptr},
                                {"default_value", nullptr},
                            }
                        },
                    }
            },
            MbEntitySchemaField{
                {
                    //User NAME
                    {"name", "name"},
                    {"type", "string"},
                    {"required", true},
                    {"primary_key", false},
                    {"system", true},
                    {"unique", false},
                    {
                        "constraints", {
                            {"min-value", 3},
                            {"max_value", nullptr},
                            {"validator", nullptr},
                            {"default_value", nullptr},
                        }
                    },
                }
            },
            MbEntitySchemaField{
                {
                    // User EMAIL
                    {"name", "email"},
                    {"type", "string"},
                    {"required", true},
                    {"primary_key", false},
                    {"system", true},
                    {"unique", true},
                    {
                        "constraints", {
                            {"min-value", 5},
                            {"max_value", nullptr},
                            {"validator", "@email"},
                            {"default_value", nullptr},
                        }
                    },
                }
            },
            MbEntitySchemaField{
                {
                    {"name", "password"},
                    {"type", "password"},
                    {"required", false},
                    {"primary_key", false},
                    {"system", true},
                    {"unique", false},
                    {
                        "constraints", {
                            {"min-value", 6},
                            {"max_value", nullptr},
                            {"validator", "@password"},
                            {"default_value", nullptr},
                        }
                    },
                }
            },
            MbEntitySchemaField{
                {
                    {"name", "avatar_url"},
                    {"type", "string"},
                    {"required", false},
                    {"primary_key", false},
                    {"system", true},
                    {"unique", false},
                    {
                        "constraints", {
                            {"min-value", nullptr},
                            {"max_value", nullptr},
                            {"validator", nullptr},
                            {"default_value", nullptr},
                        }
                    },
                }
            },
            MbEntitySchemaField{
                {
                    {"name", "email_verified"},
                    {"type", "bool"},
                    {"required", true},
                    {"primary_key", false},
                    {"system", true},
                    {"unique", false},
                    {
                        "constraints", {
                            {"min-value", nullptr},
                            {"max_value", nullptr},
                            {"validator", nullptr},
                            {"default_value", false},
                        }
                    },
                }
            }
        };
        return _auth_field_schema;
    }

    const std::vector<std::string> &MbEntitySchemaField::defaultBaseFields() {
        static const std::vector<std::string> _base_fields = {"id", "created", "updated"};
        return _base_fields;
    }

    const std::vector<std::string> &MbEntitySchemaField::defaultAuthFields() {
        static const std::vector<std::string> _auth_fields = {
            "id", "created", "updated", "name", "email", "password", "avatar_url", "email_verified"
        };
        return _auth_fields;
    }

    const std::vector<std::string> &MbEntitySchemaField::defaultEntityFieldTypes() {
        static const std::vector<std::string> _fieldTypes = {
            "string", "double", "date", "int",
            "json", "bool", "file", "files",
            "password", "secret"
        };
        return _fieldTypes;
    }
} // mantis
