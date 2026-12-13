# VitaRPS5 – version optimisée (fork perso)

Modifications par rapport à `vitaki-vitarps5-main`. Chaque endroit modifié dans le code est repéré par le commentaire `VitaRPS5-opt`.

## Ce qui change

| # | Modification | Fichiers | Effet attendu |
|---|---|---|---|
| 1 | **Pas de freeze après une image perdue** : `submit_on_missing_ref` est activé par défaut. Une migration unique l'active aussi sur une installation existante (clé `opt_defaults_migration`). | `vita/src/config.c`, `vita/include/config.h` | L'image peut « baver » quelques instants au lieu de rester figée jusqu'à la prochaine image complète. |
| 2 | **Réception réseau plus légère** : pour vider le tampon après un réveil, un seul `recv()` non bloquant remplace `select()` + `recv()` à chaque paquet. | `lib/src/takion.c` | Moins d'appels système par paquet, le fil réseau rattrape plus vite après un coup de mou du Wi-Fi. |
| 3 | **Pas de mise en veille pendant le stream** : `sceKernelPowerTick` toutes les secondes. | `vita/src/ui.c` | Plus d'écran qui s'assombrit ni de veille (donc de coupure Wi-Fi) pendant une longue cinématique. |
| 4 | **Sondes de diagnostic retirées des versions normales** : `PIPE/SOCKQ` (sceNetGetSockInfo à chaque réveil) uniquement dans les versions testing/debug (`VITARPS5_RECV_PROBES`). | `lib/src/takion.c`, `CMakeLists.txt`, `lib/CMakeLists.txt`, `tools/build.sh` | Un peu de processeur récupéré sur le fil réseau. |
| 5 | **Retour plus rapide après une perte** : une image complète (I-slice) n'est plus marquée « corrompue ». | `lib/src/videoreceiver.c`, `lib/include/chiaki/videoreceiver.h`, `vita/src/host_callbacks.c` | Fin du freeze une image plus tôt (~33 ms en 30 FPS). |
| 6 | **Débit de départ adaptatif** : une session avec trop de pertes (≥ 2 % d'images perdues) ou coupée par le réseau baisse le débit de la connexion suivante de 25 % (minimum 1,5 Mbit/s). Les longues sessions propres le font remonter jusqu'au réglage choisi. La PS5 ne renégocie pas le débit en cours de session, donc c'est le débit de départ qui compte. | `vita/src/adaptive_bitrate.c` (nouveau), `vita/src/host.c`, `vita/src/host_quit.c`, `vita/src/host_loss_profile.c` | Sur un Wi-Fi 2,4 GHz chargé, les sessions suivantes démarrent à un débit que la liaison supporte. |
| 7 | **Plafond de pertes signalées à la PS5 réglable** (`congestion_loss_cap_percent`, 1 à 50, 10 par défaut comme avant). | `lib/src/congestioncontrol.c`, `lib/src/streamconnection.c`, `lib/src/session.c`, `lib/include/chiaki/*.h`, `vita/src/host.c` | En le montant (par exemple à 20), la PS5 « entend » davantage les pertes réelles et baisse plus vite son débit. |
| 8 | **Reconnexion plus rapide** : première tentative au bout de 3 s au lieu de 9 s après une coupure réseau. Les relances existantes (toutes les ~1,25 s, 8 fois) couvrent le cas où la console n'a pas encore libéré la session. | `vita/src/host_quit.c` | Écran « Reconnexion » nettement plus court dans le cas courant. |
| 9 | Compilation automatique sur GitHub + test unitaire du débit adaptatif. | `.github/workflows/build-vpk.yml`, `test/adaptive_bitrate_tests.c`, `test/CMakeLists.txt`, `vita/CMakeLists.txt` | Le `.vpk` se compile tout seul sur GitHub. |

## Réglages dans `ux0:data/vita-chiaki/chiaki.toml` (section `[settings]`)

```toml
submit_on_missing_ref = true        # false = comportement d'origine (freeze jusqu'à l'image complète)
adaptive_bitrate = true             # false = toujours le débit du Latency Mode
congestion_loss_cap_percent = 10    # essayer 20 sur un Wi-Fi chargé
latency_mode = "balanced"           # ultra_low / low / balanced / high / max / extreme
```

## Volontairement non modifié

- La taille du tampon réseau (512 Ko), le seuil de gigue et la file audio : des essais A/B sur console documentés dans le dépôt montrent que les valeurs actuelles sont les bonnes.
- Le décodage audio (Opus) reste sur le fil réseau : le gain serait faible (le fil réseau a son propre cœur) pour une modification risquée de la bibliothèque.
- L'attente de 1 ms de la boucle d'affichage : gain inférieur à 1 ms.
