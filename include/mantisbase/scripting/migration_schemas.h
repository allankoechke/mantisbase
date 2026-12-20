/**
 * @file migration_schemas.h
 * @brief Schema helpers exposed to JS migration callbacks as `app.schemas`.
 */

#ifndef MANTISBASE_SCRIPTING_MIGRATION_SCHEMAS_H
#define MANTISBASE_SCRIPTING_MIGRATION_SCHEMAS_H

#ifdef MB_SCRIPTING_ENABLED

#include <string>

#include "mantisbase/export.h"
#include "mantisbase/scripting/script_json.h"

namespace mb {
    class MantisBase;

    class MANTISBASE_API MbMigrationSchemas {
    public:
        explicit MbMigrationSchemas(MantisBase &app);

        [[nodiscard]] MbScriptJson create(const MbScriptJson &schema) const;
        [[nodiscard]] MbScriptJson update(const std::string &name, const MbScriptJson &patch) const;
        void drop(const std::string &name) const;

    private:
        MantisBase &m_app;
    };
}

#endif // MB_SCRIPTING_ENABLED
#endif // MANTISBASE_SCRIPTING_MIGRATION_SCHEMAS_H
