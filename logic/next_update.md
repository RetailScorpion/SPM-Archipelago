# Next update

## Chests not shuffled yet

Chests the user found in game that aren't locations yet.

| Room | Found | Notes |
|---|---|---|
| 7-1 The Underwhere (an1_11) | 2026-12-06 | |

## Door keys per sub-chapter (user, 2026-12-06)

Keys of one kind should open only their own sub-chapter's locks, not any lock in the chapter. The user
expects this only affects Chapter 7's Door Keys. The other key groups (Fort, Dimension, Cave keys) each
already belong to a single sub-chapter. Check that when building it.

Flavor text for each sub-chapter's keys:

| Sub-chapter | Flavor text | Vanilla? |
|---|---|---|
| 7-1 The Underwhere | "A key to a door in The Underwhere" | yes |
| 7-2 Underwhere Road | "A key to a door in Underwhere Road" | no |
| 7-3 Overthere Stair | "A key to a door in The Overthere Stair" | no |
| 7-4 The Overthere | "A key to a door in The Overthere" | yes |

The user wrote "7-2" twice; the third line is 7-3. They confirmed 7-2 says "Underwhere Road" (2026-12-06).

Today (rules.py UNDERWHERE_KEYS): all Chapter 7 Door Keys are one pool of 5, and every lock counts the
pool. The main-line locks are an2_03 and an2_06 (7-2) and an4_01 and an4_02 (7-4). The side lock is
an1_03 (7-1, to Luigi's rooms). The keys are Door Key 49 (7-1, Queen Jaydes in an1_04), 37 and 38
(7-2, an2_03 and an2_07), and 40 twice (7-4, an4_03 and an4_04). No 7-3 key or lock is listed.

Why: the logic gets simpler. 7-1 has only one locked door, but the shared pool currently makes the
logic count an extra key there, so a key used on the side door can't leave you stuck.
