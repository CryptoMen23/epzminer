Vecteurs de test officiels rx/zecnero2
======================================

vectors-v2.json provient du depot randomx-vectors du projet Zecnero, branche
v2f/v2-vectors (https://gitlab.com/zecnero/randomx-vectors), sous licence
MIT / Apache-2.0 (voir LICENSE-MIT et LICENSE-APACHE).

Les vecteurs decrivent l'algorithme rx/zecnero2 = RandomX v2 (tevador/RandomX
v2.0.1, commit aaafe71322df6602c21a5c72937ac284724ae561) avec le sel Argon2d
Zecnero "ZecneroRX\x01" (specification Zecnero section 5.4.1). Le sel est le
seul parametre different de RandomX v2 de reference.

src/zmr_vectors.h reprend six de ces vecteurs (string_a, string_f,
chain_height_0, epoch_height_2112, nonce_all_ones, empty_input) pour
l'auto-test d'EPZminer (hash + commitment).
