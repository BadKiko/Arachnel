#pragma once

#include "job_model.h"
#include "library_model.h"

namespace arachnel::core {

struct ManualInstallSnapshot {
    JobEntry job;
    bool hadExisting = false;
    QString executableOverride;
    QString installPath;

    ManualInstallSnapshot(const JobEntry& currentJob, const LibraryGame* game)
        : job(currentJob), hadExisting(game != nullptr),
          executableOverride(game ? game->executableOverride : QString()),
          installPath(game ? game->installPath : QString()) {}

    bool matches(const JobEntry* current, const LibraryGame* game) const
    {
        return current && current->id == job.id && current->entryId == job.entryId
            && current->sourceId == job.sourceId && current->createdAt == job.createdAt
            && current->kind == job.kind && current->status == job.status
            && current->savePath == job.savePath && current->libraryId == job.libraryId
            && (game != nullptr) == hadExisting
            && (!game || (game->executableOverride == executableOverride
                          && game->installPath == installPath));
    }

    bool canCommit(const JobEntry* current, const LibraryGame* game,
                   const QString& folder, const QString& executable) const
    {
        return !folder.isEmpty() && !executable.isEmpty() && matches(current, game);
    }
};

} // namespace arachnel::core
