use std::ffi::{c_char, CStr};
use std::path::PathBuf;
use std::time::Duration;

use encoding_rs::WINDOWS_1252;
use mysql::prelude::Queryable;
use mysql::{Conn, Opts, OptsBuilder, Row, SslOpts, Value};

pub(crate) fn connection_options(url: &str, ca_variable: &str) -> Option<OptsBuilder> {
    let opts = Opts::from_url(url).ok()?;
    opts.get_db_name().filter(|name| !name.is_empty())?;
    let host = opts.get_ip_or_hostname();
    let local = matches!(host.as_ref(), "localhost" | "127.0.0.1" | "::1" | "[::1]");
    let ca = std::env::var_os(ca_variable).map(PathBuf::from);
    let tls = if local && ca.is_none() {
        None
    } else {
        Some(SslOpts::default().with_root_cert_path(ca))
    };
    let timeout = Some(Duration::from_secs(5));
    Some(
        OptsBuilder::from_opts(opts)
            .prefer_socket(false)
            .tcp_connect_timeout(timeout)
            .read_timeout(timeout)
            .write_timeout(timeout)
            .ssl_opts(tls),
    )
}

pub struct GameDatabase {
    connection: Conn,
    rows: std::vec::IntoIter<Row>,
    current: Option<Row>,
    last_server_error: u32,
}

impl GameDatabase {
    fn open(url: &str) -> Option<Self> {
        let options = connection_options(url, "T4C_DATABASE_CA")?;
        let mut connection = Conn::new(options).ok()?;
        // The legacy SQL builders double single quotes in text values.
        connection
            .query_drop(
                "SET SESSION sql_mode=CONCAT_WS(',',NULLIF(@@sql_mode,''),'NO_BACKSLASH_ESCAPES')",
            )
            .ok()?;
        Some(Self {
            connection,
            rows: Vec::new().into_iter(),
            current: None,
            last_server_error: 0,
        })
    }

    fn clear(&mut self) {
        self.rows = Vec::new().into_iter();
        self.current = None;
    }

    fn column(&self, index: usize) -> Option<&Value> {
        self.current.as_ref()?.as_ref(index.checked_sub(1)?)
    }
}

#[no_mangle]
pub unsafe extern "C" fn t4c_db_open(url: *const c_char) -> *mut GameDatabase {
    if url.is_null() {
        return std::ptr::null_mut();
    }
    unsafe { CStr::from_ptr(url) }
        .to_str()
        .ok()
        .and_then(GameDatabase::open)
        .map_or(std::ptr::null_mut(), |db| Box::into_raw(Box::new(db)))
}

#[no_mangle]
pub unsafe extern "C" fn t4c_db_close(db: *mut GameDatabase) {
    if !db.is_null() {
        drop(unsafe { Box::from_raw(db) });
    }
}

#[no_mangle]
pub unsafe extern "C" fn t4c_db_clear(db: *mut GameDatabase) {
    if let Some(db) = unsafe { db.as_mut() } {
        db.clear();
    }
}

#[no_mangle]
pub unsafe extern "C" fn t4c_db_query(db: *mut GameDatabase, query: *const c_char) -> i32 {
    let Some(db) = (unsafe { db.as_mut() }) else {
        return 0;
    };
    db.clear();
    db.last_server_error = 0;
    if query.is_null() {
        return 0;
    }
    let (query, _, _) = WINDOWS_1252.decode(unsafe { CStr::from_ptr(query) }.to_bytes());
    // Preparing the statement keeps each legacy query to one command.
    match db.connection.exec::<Row, _, _>(query.as_ref(), ()) {
        Ok(rows) => {
            db.rows = rows.into_iter();
            1
        }
        Err(mysql::Error::MySqlError(error)) => {
            db.last_server_error = u32::from(error.code);
            0
        }
        Err(_) => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn t4c_db_last_server_error(db: *const GameDatabase) -> u32 {
    (unsafe { db.as_ref() }).map_or(0, |db| db.last_server_error)
}

#[no_mangle]
pub unsafe extern "C" fn t4c_db_fetch(db: *mut GameDatabase) -> i32 {
    let Some(db) = (unsafe { db.as_mut() }) else {
        return 0;
    };
    db.current = db.rows.next();
    i32::from(db.current.is_some())
}

#[no_mangle]
pub unsafe extern "C" fn t4c_db_alive(db: *mut GameDatabase) -> i32 {
    let Some(db) = (unsafe { db.as_mut() }) else {
        return 0;
    };
    i32::from(db.connection.ping().is_ok())
}

fn read_column<T: mysql::prelude::FromValue>(
    db: *const GameDatabase,
    column: usize,
    output: *mut T,
) -> i32 {
    let (Some(db), Some(output)) = (unsafe { db.as_ref() }, unsafe { output.as_mut() }) else {
        return 0;
    };
    let Some(value) = db.column(column) else {
        return 0;
    };
    match mysql::from_value_opt(value.clone()) {
        Ok(value) => {
            *output = value;
            1
        }
        Err(_) => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn t4c_db_u32(
    db: *const GameDatabase,
    column: usize,
    output: *mut u32,
) -> i32 {
    read_column(db, column, output)
}

#[no_mangle]
pub unsafe extern "C" fn t4c_db_i32(
    db: *const GameDatabase,
    column: usize,
    output: *mut i32,
) -> i32 {
    read_column(db, column, output)
}

#[no_mangle]
pub unsafe extern "C" fn t4c_db_double(
    db: *const GameDatabase,
    column: usize,
    output: *mut f64,
) -> i32 {
    read_column(db, column, output)
}

#[no_mangle]
pub unsafe extern "C" fn t4c_db_string(
    db: *const GameDatabase,
    column: usize,
    output: *mut c_char,
    capacity: usize,
) -> i32 {
    let Some(db) = (unsafe { db.as_ref() }) else {
        return 0;
    };
    if output.is_null() || capacity == 0 || capacity > isize::MAX as usize {
        return 0;
    }
    let Some(value) = db.column(column) else {
        return 0;
    };
    let Ok(bytes) = mysql::from_value_opt::<Vec<u8>>(value.clone()) else {
        return 0;
    };
    let Ok(text) = std::str::from_utf8(&bytes) else {
        return 0;
    };
    let (legacy, _, _) = WINDOWS_1252.encode(text);
    let copied = legacy.len().min(capacity - 1);
    unsafe {
        std::ptr::copy_nonoverlapping(legacy.as_ptr(), output.cast::<u8>(), copied);
        *output.add(copied) = 0;
    }
    1
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::CString;

    #[test]
    #[ignore = "requires an isolated MariaDB test server"]
    fn creates_world_state_and_commits_or_rolls_back_saves() {
        let url = std::env::var("T4C_TEST_MYSQL_URL").unwrap();
        let db = Box::into_raw(Box::new(GameDatabase::open(&url).unwrap()));
        let _owned = DatabaseHandle(db);
        let schema = include_str!("../../../database/mariadb/002-world-state.sql");
        for statement in schema.split(';').map(str::trim).filter(|s| !s.is_empty()) {
            let statement = CString::new(statement).unwrap();
            assert_eq!(
                unsafe { t4c_db_query(db, statement.as_ptr()) },
                1,
                "Failed to apply {statement:?}"
            );
        }

        let send = |sql: &CStr| {
            assert_eq!(
                unsafe { t4c_db_query(db, sql.as_ptr()) },
                1,
                "Failed to run {sql:?}"
            )
        };
        let read_u32 = |column| {
            let mut value = 0;
            assert_eq!(unsafe { t4c_db_u32(db, column, &mut value) }, 1);
            value
        };
        let read_string = |column| {
            let mut value = [0; 64];
            assert_eq!(
                unsafe { t4c_db_string(db, column, value.as_mut_ptr(), value.len()) },
                1
            );
            unsafe { CStr::from_ptr(value.as_ptr()) }
                .to_bytes()
                .to_vec()
        };

        send(c"INSERT INTO OnlineUsers VALUES ('test', 'test-instance', 'Player', '127.0.0.1')");
        send(c"SELECT AccountName FROM OnlineUsers WHERE IPaddr='127.0.0.1'");
        assert_eq!(unsafe { t4c_db_fetch(db) }, 1);
        assert_eq!(read_string(1), b"test");
        assert_eq!(unsafe { t4c_db_fetch(db) }, 0);

        send(
            c"INSERT INTO PlayingCharacters (
            UserID,PlayerName,AccountName,Strength,Endurance,Agility,Intelligence,Wisdom,Luck,
            AttackSkill,DodgeSkill,XP,CurrentLevel,CurrentHP,MaxHP,CurrentMana,MaxMana,Gold,wlX,wlY,
            wlWorld,SkillPnts,StatPnts,Corpse,Appearance,Karma,Gender,ListingTitle,ListingMisc,
            MoveExhaust,MentalExhaust,AttackExhaust
        ) VALUES (1,'Andr\xe9','test',10,10,10,10,10,100,10,10,5.25,1,10,10,10,10,100,
            500,600,0,0,0,0,1,-1,0,'','',0,0,0)",
        );

        send(c"START TRANSACTION");
        send(c"INSERT INTO PlayerItems VALUES (1, 200, 0, 'Sword', 2)");
        send(
            c"UPDATE PlayingCharacters SET Gold=125, ListingTitle='d''Arakas\\Sud' WHERE UserID=1",
        );
        send(c"COMMIT");

        send(c"START TRANSACTION");
        send(c"DELETE FROM PlayerItems WHERE OwnerID=1");
        assert_eq!(
            unsafe { t4c_db_query(db, c"UPDATE nonexistent SET Qty=9".as_ptr()) },
            0
        );
        assert_eq!(unsafe { t4c_db_last_server_error(db) }, 1146);
        send(c"ROLLBACK");
        assert_eq!(unsafe { t4c_db_last_server_error(db) }, 0);

        // Verify committed state using a new database connection.
        let mut reader = GameDatabase::open(&url).unwrap();
        assert_eq!(
            reader
                .connection
                .query_first::<u32, _>("SELECT Qty FROM PlayerItems")
                .unwrap(),
            Some(2)
        );
        let query =
            c"SELECT PlayerName,Gold,ListingTitle,XP,Karma FROM PlayingCharacters WHERE UserID=1";
        send(query);
        assert_eq!(unsafe { t4c_db_fetch(db) }, 1);
        assert_eq!(read_string(1), b"Andr\xe9");
        assert_eq!(read_u32(2), 125);
        assert_eq!(read_string(3), b"d'Arakas\\Sud");
        let mut xp = 0.0;
        assert_eq!(unsafe { t4c_db_double(db, 4, &mut xp) }, 1);
        assert_eq!(xp, 5.25);
        let mut karma = 0;
        assert_eq!(unsafe { t4c_db_i32(db, 5, &mut karma) }, 1);
        assert_eq!(karma, -1);

        send(
            c"INSERT INTO LogDeath2 (`TimeStamp`, Victime, Assassin, `Type`)
                VALUES ('20261217180910', 'test', 'Goblin', 1)",
        );
        send(
            c"INSERT INTO LogGameop (`Level`,`TimeStamp`,LogInfo)
                VALUES ('notice','20261217180910','test')",
        );
        send(c"DELETE FROM OnlineUsers WHERE MachineName='test-instance'");
        send(c"SELECT AccountName FROM OnlineUsers WHERE MachineName='test-instance'");
        assert_eq!(unsafe { t4c_db_fetch(db) }, 0);
    }

    struct DatabaseHandle(*mut GameDatabase);

    impl Drop for DatabaseHandle {
        fn drop(&mut self) {
            unsafe { t4c_db_close(self.0) };
        }
    }
}
