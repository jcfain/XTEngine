#ifndef T_MEDIALIBRARYCACHE_H
#define T_MEDIALIBRARYCACHE_H

#include <QObject>

// Unit tests for MediaLibraryCache: the in-memory library list with its
// many find-by-* lookups (ID, name, path, thumb, subtitle, alt script, key).
class T_MediaLibraryCache : public QObject
{
    Q_OBJECT

private slots:
    // Basic list behaviour.
    void appendAndLength();
    void prependInsertsAtFront();
    void atAndValueReturnItems();
    void indexOfReturnsPosition();
    void removeDeletesById();
    void updateReplacesById();
    void clearEmptiesCache();

    // findItemByID / findItemIndexByID.
    void findItemByIdFound();
    void findItemByIdNotFound();
    void findItemIndexByIdFound();
    void findItemIndexByIdNotFound();

    // Name lookups (case-insensitive).
    void findItemByNameNoExtension();
    void findItemByName();
    void findItemByNameNotFound();

    // Path lookups (case-insensitive).
    void findItemByMediaPath();
    void findItemByPartialMediaPathStartsWith();
    void findItemByPartialMediaPathEndsWith();
    void findItemByThumbPath();
    void findItemByPartialThumbPath();

    // Subtitle lookups.
    void findItemBySubtitle();
    void findItemByPartialSubtitle();

    // Alt-script lookups (only ALTERNATE scripts match).
    void findItemByAltScript();
    void findItemByAltScriptIgnoresMainScripts();
    void findItemByPartialAltScript();

    // Metadata key lookup (case-sensitive).
    void findItemByMetadataKey();
    void findItemByMetadataKeyIsCaseSensitive();

    // Reference lookup: ID, then nameNoExtension, then path.
    void findItemByReferenceById();
    void findItemByReferenceByName();
    void findItemByReferenceByPath();

    // Progress.
    void getProgressReflectsPosition();
};

#endif // T_MEDIALIBRARYCACHE_H
