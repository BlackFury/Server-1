use std::ffi::{c_char, CStr};
use std::path::PathBuf;
use std::slice;
use std::time::Duration;

use encoding_rs::WINDOWS_1252;
use mysql::prelude::Queryable;
use mysql::{Opts, OptsBuilder, Pool, PoolConstraints, PoolOpts, SslOpts};

const DATABASE_ERROR: i32 = -1;
const ACCOUNT_MISSING: i32 = 0;
const ACCOUNT_FOUND: i32 = 1;

pub struct AuthDatabase(Pool);

fn open(url: &str) -> Option<AuthDatabase> {
    let opts = Opts::from_url(url).ok()?;
    opts.get_db_name().filter(|name| !name.is_empty())?;
    let host = opts.get_ip_or_hostname();
    let local = matches!(host.as_ref(), "localhost" | "127.0.0.1" | "::1" | "[::1]");
    let ca = std::env::var_os("T4C_AUTH_MYSQL_CA").map(PathBuf::from);
    let tls = if local && ca.is_none() {
        None
    } else {
        Some(SslOpts::default().with_root_cert_path(ca))
    };
    let timeout = Some(Duration::from_secs(5));
    let constraints = PoolConstraints::new(0, 4)?;
    let opts = OptsBuilder::from_opts(opts)
        .prefer_socket(false)
        .tcp_connect_timeout(timeout)
        .read_timeout(timeout)
        .write_timeout(timeout)
        .pool_opts(PoolOpts::default().with_constraints(constraints))
        .ssl_opts(tls);

    Pool::new(opts).ok().map(AuthDatabase)
}

#[no_mangle]
pub unsafe extern "C" fn t4c_auth_open(url: *const c_char) -> *mut AuthDatabase {
    if url.is_null() {
        return std::ptr::null_mut();
    }
    let Ok(url) = unsafe { CStr::from_ptr(url) }.to_str() else {
        return std::ptr::null_mut();
    };
    open(url)
        .map(|database| Box::into_raw(Box::new(database)))
        .unwrap_or(std::ptr::null_mut())
}

#[no_mangle]
pub unsafe extern "C" fn t4c_auth_close(database: *mut AuthDatabase) {
    if !database.is_null() {
        drop(unsafe { Box::from_raw(database) });
    }
}

#[no_mangle]
pub unsafe extern "C" fn t4c_auth_ping(database: *const AuthDatabase) -> i32 {
    let Some(database) = (unsafe { database.as_ref() }) else {
        return DATABASE_ERROR;
    };
    match database
        .0
        .get_conn()
        .and_then(|mut connection| connection.query_drop("SELECT 1"))
    {
        Ok(()) => 1,
        Err(_) => DATABASE_ERROR,
    }
}

#[no_mangle]
pub unsafe extern "C" fn t4c_auth_write_credits(
    database: *const AuthDatabase,
    query: *const c_char,
    account: *const c_char,
    credits: u32,
) -> i32 {
    let Some(database) = (unsafe { database.as_ref() }) else {
        return DATABASE_ERROR;
    };
    if query.is_null() || account.is_null() {
        return DATABASE_ERROR;
    }
    let (query, _, _) = WINDOWS_1252.decode(unsafe { CStr::from_ptr(query) }.to_bytes());
    let (account, _, _) = WINDOWS_1252.decode(unsafe { CStr::from_ptr(account) }.to_bytes());
    match database.0.get_conn().and_then(|mut connection| {
        connection.exec_drop(query.as_ref(), (credits, account.as_ref()))
    }) {
        Ok(()) => 1,
        Err(_) => DATABASE_ERROR,
    }
}

fn lookup(
    database: &AuthDatabase,
    query: &[u8],
    account: &[u8],
    password: &mut [u8],
    credits: Option<&mut u32>,
) -> Result<bool, ()> {
    let (query, _, _) = WINDOWS_1252.decode(query);
    let (account, _, _) = WINDOWS_1252.decode(account);
    let mut connection = database.0.get_conn().map_err(|_| ())?;
    let row: Option<mysql::Row> = connection
        .exec_first(query.as_ref(), (account.as_ref(),))
        .map_err(|_| ())?;
    let Some(row) = row else {
        return Ok(false);
    };
    let (stored_password, stored_credits) = if credits.is_some() {
        mysql::from_row_opt::<(Option<Vec<u8>>, Option<u32>)>(row).map_err(|_| ())?
    } else {
        let (password,) = mysql::from_row_opt::<(Option<Vec<u8>>,)>(row).map_err(|_| ())?;
        (password, None)
    };
    let stored_password = stored_password.ok_or(())?;
    let stored_password = std::str::from_utf8(&stored_password).map_err(|_| ())?;
    let (bytes, _, invalid_encoding) = WINDOWS_1252.encode(stored_password);
    if invalid_encoding || bytes.contains(&0) || bytes.len() >= password.len() {
        return Err(());
    }
    password[..bytes.len()].copy_from_slice(&bytes);
    password[bytes.len()] = 0;
    if let (Some(credits), Some(value)) = (credits, stored_credits) {
        *credits = value;
    }
    Ok(true)
}

#[no_mangle]
pub unsafe extern "C" fn t4c_auth_lookup(
    database: *const AuthDatabase,
    query: *const c_char,
    account: *const c_char,
    password: *mut c_char,
    capacity: usize,
    credits: *mut u32,
) -> i32 {
    if database.is_null()
        || query.is_null()
        || account.is_null()
        || password.is_null()
        || capacity == 0
        || capacity > isize::MAX as usize
    {
        return DATABASE_ERROR;
    }
    let database = unsafe { &*database };
    let query = unsafe { CStr::from_ptr(query) }.to_bytes();
    let account = unsafe { CStr::from_ptr(account) }.to_bytes();
    let password = unsafe { slice::from_raw_parts_mut(password.cast::<u8>(), capacity) };
    password[0] = 0;
    let credits = unsafe { credits.as_mut() };

    match lookup(database, query, account, password, credits) {
        Ok(true) => ACCOUNT_FOUND,
        Ok(false) => ACCOUNT_MISSING,
        Err(()) => DATABASE_ERROR,
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::CString;

    #[test]
    fn rejects_invalid_database_urls() {
        for url in ["", "mysql://127.0.0.1", "mssql://127.0.0.1/test"] {
            let url = CString::new(url).unwrap();
            assert!(unsafe { t4c_auth_open(url.as_ptr()) }.is_null());
        }
    }

    #[test]
    #[ignore = "requires an isolated MariaDB test server"]
    fn reads_legacy_accounts_through_the_c_interface() {
        let url = CString::new(std::env::var("T4C_TEST_MYSQL_URL").unwrap()).unwrap();
        let database = unsafe { t4c_auth_open(url.as_ptr()) };
        assert!(!database.is_null());
        let database = DatabaseHandle(database);
        let mut connection = unsafe { &*database.0 }.0.get_conn().unwrap();
        connection
            .query_drop(include_str!("../../../database/mariadb/001-accounts.sql"))
            .unwrap();
        assert_eq!(unsafe { t4c_auth_ping(database.0) }, 1);
        connection
            .exec_batch(
                "INSERT INTO T4CUsers VALUES (?, ?, ?, ?)",
                [
                    ("andré", Some("été".to_owned()), Some(42), true),
                    ("o'reilly", Some("legacy".to_owned()), None, true),
                    ("locked", Some("secret".to_owned()), Some(42), false),
                    ("oversize", Some("x".repeat(249)), None, true),
                ],
            )
            .unwrap();

        let with_credits = c"SELECT password, credits FROM T4CUsers WHERE Account=? AND Enabled";
        let without_credits = c"SELECT password FROM T4CUsers WHERE Account=? AND Enabled";
        let mut password = [0; 250];
        let mut credits = u32::MAX;
        let mut read = |sql: &CStr, account: &CStr, credits: Option<&mut u32>| {
            let result = unsafe {
                t4c_auth_lookup(
                    database.0,
                    sql.as_ptr(),
                    account.as_ptr(),
                    password.as_mut_ptr(),
                    password.len(),
                    credits.map_or(std::ptr::null_mut(), |v| v),
                )
            };
            let value = unsafe { CStr::from_ptr(password.as_ptr()) };
            (result, value.to_bytes().to_vec())
        };

        assert_eq!(
            read(with_credits, c"andr\xe9", Some(&mut credits)),
            (ACCOUNT_FOUND, b"\xe9t\xe9".to_vec())
        );
        assert_eq!(credits, 42);
        credits = u32::MAX;
        assert_eq!(
            read(with_credits, c"o'reilly", Some(&mut credits)),
            (ACCOUNT_FOUND, b"legacy".to_vec())
        );
        assert_eq!(credits, u32::MAX);
        assert_eq!(
            read(without_credits, c"o'reilly", None),
            (ACCOUNT_FOUND, b"legacy".to_vec())
        );
        assert_eq!(read(without_credits, c"locked", None).0, ACCOUNT_MISSING);
        assert_eq!(read(without_credits, c"missing", None).0, ACCOUNT_MISSING);
        assert_eq!(read(without_credits, c"oversize", None).1.len(), 249);
        let write = c"UPDATE T4CUsers SET Credits=? WHERE Account=?";
        assert_eq!(
            unsafe { t4c_auth_write_credits(database.0, write.as_ptr(), c"andr\xe9".as_ptr(), 12) },
            1
        );
        assert_eq!(
            read(with_credits, c"andr\xe9", Some(&mut credits)).0,
            ACCOUNT_FOUND
        );
        assert_eq!(credits, 12);
        assert_eq!(
            read(
                c"SELECT missing_column FROM T4CUsers WHERE Account=?",
                c"andré",
                None
            )
            .0,
            DATABASE_ERROR
        );
    }

    struct DatabaseHandle(*mut AuthDatabase);

    impl Drop for DatabaseHandle {
        fn drop(&mut self) {
            unsafe { t4c_auth_close(self.0) };
        }
    }
}
