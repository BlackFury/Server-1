# MariaDB

Importe les scripts suivants dans la même base MariaDB de test, dans l’ordre.

1. `001-accounts.sql`
2. `002-world-state.sql`

Définis `T4C_DATABASE_URL` dans l’environnement du processus serveur. Son format est `mysql://utilisateur:mot_de_passe@hote:3306/base`. Encode les caractères réservés dans les identifiants. Le serveur utilise une connexion TLS vérifiée pour un hôte distant. Pour une autorité de certification privée, renseigne le chemin du fichier PEM dans `T4C_DATABASE_CA`.

Par défaut, le serveur lit les comptes dans cette base. Tu peux conserver une base de comptes distincte en renseignant `T4C_AUTH_MYSQL_URL` et, si nécessaire, `T4C_AUTH_MYSQL_CA`.

La base neuve doit recevoir au moins un compte de test dans `T4CUsers`. La vérification des mots de passe suit encore le protocole historique. Utilise des identifiants de test réservés à cette installation. Le serveur a aussi besoin des WDA du monde et de la configuration de ses modules de jeu.
