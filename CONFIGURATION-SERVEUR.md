# Configuration du serveur

Les comptes, les personnages, les flags et les sauvegardes de jeu restent dans MariaDB.
Le serveur conserve ses réglages dans `server-config.sqlite3`, à côté de l'exécutable.
Le build utilise WinSQLite, fourni par Windows, via le SDK Windows 10 ou 11.

## Reprendre une installation existante

Arrête l'ancien serveur et utilise le nouvel exécutable dans le dossier du serveur.
Depuis ce dossier, lance une fois la commande suivante avec un compte qui peut lire les clés existantes et écrire dans le dossier.

```powershell
& '.\T4C Server.exe' --import-registry
```

Cette commande lit la vue 64 bits de `HKLM\Software\Vircom\The 4th Coming Server`.
Si l'installation utilisait la vue 32 bits, lance plutôt `--import-registry-32`.
L'import reprend les valeurs texte et DWORD. Il reprend aussi le chemin `NPCFile` des réglages de l'éditeur s'il est présent. Les anciens marqueurs de redémarrage, d'incident et de rechargement sont ignorés.
L'import s'exécute dans une seule transaction. Une erreur laisse la configuration sans import partiel. Une base déjà initialisée est préservée et l'ancien registre reste disponible pour l'ancien exécutable.

Une fois le fichier créé, lance le nouveau serveur directement depuis son dossier.

```powershell
& '.\T4C Server.exe' -m
```

Garde la variable d'environnement `T4C_DATABASE_URL` déjà configurée. Le lancement direct remplace l'ancien script de test qui écrivait les réglages dans le registre.

## Créer une configuration locale de test

Pour une installation neuve, `--init-local-config` crée un fichier initialisé avec l'IPv4 de boucle locale, les ports UDP du kit de test, la langue anglaise, les DLL du serveur et les objets de départ du kit. Place d'abord l'exécutable dans le dossier où tu comptes le lancer, avec ses DLL et ses fichiers de monde.

## Modifier les paramètres

Serveur arrêté, ouvre le fichier avec ton éditeur SQLite. La table `config_sections` contient les sections et la table `config_settings` contient les colonnes `section`, `name` et `value`. Les valeurs texte correspondent aux anciennes chaînes, les entiers aux anciens DWORD. Les sections du serveur sont préfixées par `Server` et les réglages utilisés de l'éditeur se trouvent sous `Editors`.

Par exemple, pour désigner un compte MariaDB existant comme superutilisateur, remplace `testeur` dans cette requête et redémarre le serveur.

```sql
INSERT OR REPLACE INTO config_settings (section, name, value)
VALUES ('Server\GeneralConfig', 'SuperUser', 'testeur');
```

Le fichier hérite des droits d'accès du dossier de l'exécutable. Réserve l'écriture à ton compte d'administration et au compte qui lance le serveur. Conserve les sauvegardes de configuration dans un emplacement protégé, car les réglages importés peuvent inclure la clé GM ou des identifiants de services.

## Vérifier le stockage SQLite sous Linux

Le stockage partagé est dans `ServerConfiguration.cpp`. Le serveur Windows l’utilise à travers son adaptateur historique, qui effectue aussi l’import du registre. Le module partagé utilise WinSQLite sous Windows et SQLite sous Linux, avec le même schéma.

Avec un compilateur C++14 et les en-têtes de développement SQLite, lance le test depuis la racine du dépôt. Le test écrit sa propre base dans un répertoire temporaire.

```sh
temp_dir=$(mktemp -d)
c++ -std=c++14 -I 'T4C Server' 'T4C Server/ServerConfiguration.cpp' \
    config/tests/server-configuration.cpp -lsqlite3 -o "$temp_dir/test-config"
"$temp_dir/test-config" "$temp_dir/server-config.sqlite3"
```

Cette vérification couvre le stockage SQLite. Le binaire serveur complet reste à porter.
