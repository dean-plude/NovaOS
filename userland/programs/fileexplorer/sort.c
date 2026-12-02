#include "sort.h"
#include <stdlib.h>
#include <string.h>

static int ordinal(const WCHAR *left, const WCHAR *right)
{
    int result = CompareStringOrdinal(left, -1, right, -1, TRUE);
    return result == CSTR_LESS_THAN ? -1 : result == CSTR_GREATER_THAN ? 1 : 0;
}

static int compare_entry(const ExplorerEntry *left, const ExplorerEntry *right,
                         ExplorerSortMode mode, BOOL descending)
{
    BOOL left_directory = (left->attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    BOOL right_directory = (right->attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (left_directory != right_directory) return left_directory ? -1 : 1;

    int result = 0;
    switch (mode) {
    case EXPLORER_SORT_DATE_MODIFIED:
        result = CompareFileTime(&left->last_write, &right->last_write);
        break;
    case EXPLORER_SORT_TYPE:
        result = ordinal(left->type_name, right->type_name);
        break;
    case EXPLORER_SORT_SIZE:
        result = left->bytes < right->bytes ? -1 : left->bytes > right->bytes ? 1 : 0;
        break;
    case EXPLORER_SORT_NAME:
    default:
        result = ordinal(left->name, right->name);
        break;
    }
    if (result && descending) result = -result;
    return result ? result : ordinal(left->name, right->name);
}

static void merge(ExplorerEntry *items, ExplorerEntry *scratch, SIZE_T begin,
                  SIZE_T middle, SIZE_T end, ExplorerSortMode mode, BOOL descending)
{
    SIZE_T left = begin, right = middle, out = begin;
    while (left < middle && right < end) {
        if (compare_entry(&items[left], &items[right], mode, descending) <= 0)
            scratch[out++] = items[left++];
        else
            scratch[out++] = items[right++];
    }
    while (left < middle) scratch[out++] = items[left++];
    while (right < end) scratch[out++] = items[right++];
    memcpy(items + begin, scratch + begin, (end - begin) * sizeof(*items));
}

static void sort_range(ExplorerEntry *items, ExplorerEntry *scratch, SIZE_T begin,
                       SIZE_T end, ExplorerSortMode mode, BOOL descending)
{
    if (end - begin < 2) return;
    SIZE_T middle = begin + (end - begin) / 2;
    sort_range(items, scratch, begin, middle, mode, descending);
    sort_range(items, scratch, middle, end, mode, descending);
    merge(items, scratch, begin, middle, end, mode, descending);
}

BOOL ExplorerSortDirectory(ExplorerDirectory *directory, ExplorerSortMode mode,
                           BOOL descending)
{
    if (!directory || (directory->count && !directory->entries) ||
        mode < EXPLORER_SORT_NAME || mode > EXPLORER_SORT_SIZE)
        return FALSE;
    if (directory->count < 2) return TRUE;
    if (directory->count > SIZE_MAX / sizeof(*directory->entries)) return FALSE;
    ExplorerEntry *scratch = malloc(directory->count * sizeof(*scratch));
    if (!scratch) return FALSE;
    sort_range(directory->entries, scratch, 0, directory->count, mode, descending);
    free(scratch);
    return TRUE;
}
