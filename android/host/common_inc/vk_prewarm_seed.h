/* The common libnxhost.so's stand-in for the generated vk_prewarm_seed.h (dm/games/game.py seed): vka_pso.c reads dm_vk_prewarm_seed / dm_vk_prewarm_seed_len, here the pointer and
   length the game's profile library registered with nxhost_set_prewarm_seed (nxprofile_store.c); length 0 until then and for a profile without a seed */
#pragma once
#include <stddef.h>
#include <stdint.h>
extern const unsigned char *nxhost_prewarm_seed;
extern size_t nxhost_prewarm_seed_len;
#define dm_vk_prewarm_seed nxhost_prewarm_seed
#define dm_vk_prewarm_seed_len nxhost_prewarm_seed_len

extern const uint64_t *nxhost_prewarm_compute_seed;
extern size_t nxhost_prewarm_compute_seed_len;
#define dm_vk_prewarm_compute_seed nxhost_prewarm_compute_seed
#define dm_vk_prewarm_compute_seed_len nxhost_prewarm_compute_seed_len

// Build-specific pipeline recipes (game.py seed from vk_prewarm.tsv; vka_pso.c pw_build_recipes), registered by the profile library with nxhost_set_prewarm_recipes; length 0 for none
#define DM_VK_BUILD_RECIPES 1
struct dm_vk_recipe_mod { const char *name, *id; };
extern const unsigned char *nxhost_prewarm_recipes;
extern size_t nxhost_prewarm_recipes_len;
extern const struct dm_vk_recipe_mod *nxhost_prewarm_recipe_mods;
extern size_t nxhost_prewarm_recipe_mods_n;
#define dm_vk_recipes nxhost_prewarm_recipes
#define dm_vk_recipes_len nxhost_prewarm_recipes_len
#define dm_vk_recipe_modules nxhost_prewarm_recipe_mods
#define dm_vk_recipe_modules_n nxhost_prewarm_recipe_mods_n

// The starter list (game.py seed from vk_starter.tsv; vka_starter.h), registered with nxhost_set_starter; length 0 for none
#define DM_VK_STARTER_LIST 1
extern const unsigned char *nxhost_starter;
extern size_t nxhost_starter_len;
#define dm_vk_starter nxhost_starter
#define dm_vk_starter_len nxhost_starter_len
