/* PrismOS - offline map core (pure logic).
 *
 * 110-app program batch 55 (105/110). Bundled simplified
 * outline polygons and city places (own data, drawn from
 * approximate coordinates; not survey data and not for
 * navigation), equirectangular projection with pan and
 * zoom, place search, and loading a user map file in a
 * simple TSV format (map.txt) that replaces the bundled
 * places and outlines.
 */
#ifndef PRISM_OFFMAPCORE_H
#define PRISM_OFFMAPCORE_H

#include <stddef.h>
#include <stdint.h>

#define OFFMAP_PLACES_MAX 64
#define OFFMAP_LINES_MAX 8
#define OFFMAP_POINTS_MAX 64

typedef struct {
    char name[32];
    char name_ja[32];
    int lat100; /* degrees x100 */
    int lon100;
} offmap_place;

typedef struct {
    int lat100[OFFMAP_POINTS_MAX];
    int lon100[OFFMAP_POINTS_MAX];
    int count;
    int closed;
} offmap_line;

typedef struct {
    offmap_place places[OFFMAP_PLACES_MAX];
    int place_count;
    offmap_line lines[OFFMAP_LINES_MAX];
    int line_count;
    int bundled; /* 1 = bundled data, 0 = map.txt */
} offmap_data;

/* Fill with the bundled simplified map. */
void offmap_bundled(offmap_data *data);
/* Parse map.txt content:
 *   P<TAB>name<TAB>lat100<TAB>lon100
 *   L<TAB>lat100,lon100;lat100,lon100;...
 * Returns place count, or -1 when nothing usable. */
int offmap_parse(offmap_data *data, const char *buf,
                 size_t len);
/* Substring search over place names (ASCII
 * case-insensitive). Returns match count. */
int offmap_search(const offmap_data *data, const char *query,
                  int *out, int out_max);
/* Project lat/lon x100 to screen pixels. scale is pixels
 * per degree x100 (100 = 1 px per degree). Longitude is
 * compressed by cos(center latitude) approximated with an
 * integer table. Returns 0 always; x/y may be off-screen. */
void offmap_project(int lat100, int lon100,
                    int center_lat100, int center_lon100,
                    int scale, int w, int h, int *x, int *y);

#endif
