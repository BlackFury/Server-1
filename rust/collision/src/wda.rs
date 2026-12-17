use std::ffi::{c_char, CStr};
use std::fs::{File, OpenOptions};
use std::io::{self, Read, Seek, Write};
use std::path::Path;

use encoding_rs::WINDOWS_1252;

pub const MASK_LENGTH: usize = 3418;
const BLOCK_SIZE: usize = 8192;

pub struct WdaStream {
    file: File,
}

impl WdaStream {
    pub fn open(path: &Path) -> io::Result<Self> {
        OpenOptions::new()
            .read(true)
            .write(true)
            .open(path)
            .map(|file| Self { file })
    }

    pub fn create(path: &Path) -> io::Result<Self> {
        OpenOptions::new()
            .read(true)
            .write(true)
            .create(true)
            .truncate(true)
            .open(path)
            .map(|file| Self { file })
    }

    pub fn remaining(&mut self) -> io::Result<u64> {
        Ok(self
            .file
            .metadata()?
            .len()
            .saturating_sub(self.file.stream_position()?))
    }

    pub fn read(&mut self, data: &mut [u8], mask: &[u8; MASK_LENGTH]) -> io::Result<()> {
        let offset = self.file.stream_position()? as u32;
        self.file.read_exact(data)?;
        transform(data, mask, offset);
        Ok(())
    }

    pub fn write(&mut self, data: &[u8], mask: &[u8; MASK_LENGTH]) -> io::Result<()> {
        let mut offset = self.file.stream_position()? as u32;
        let mut buffer = [0; BLOCK_SIZE];
        for chunk in data.chunks(BLOCK_SIZE) {
            let buffer = &mut buffer[..chunk.len()];
            buffer.copy_from_slice(chunk);
            transform(buffer, mask, offset);
            self.file.write_all(buffer)?;
            offset = offset.wrapping_add(chunk.len() as u32);
        }
        Ok(())
    }
}

fn transform(data: &mut [u8], mask: &[u8; MASK_LENGTH], mut offset: u32) {
    for byte in data {
        *byte ^= mask[offset as usize % MASK_LENGTH];
        offset = offset.wrapping_add(1);
    }
}

#[no_mangle]
pub unsafe extern "C" fn t4c_wda_open(path: *const c_char, create: i32) -> *mut WdaStream {
    if path.is_null() {
        return std::ptr::null_mut();
    }
    let (path, _, _) = WINDOWS_1252.decode(unsafe { CStr::from_ptr(path) }.to_bytes());
    let path = Path::new(path.as_ref());
    let stream = if create == 0 {
        WdaStream::open(path)
    } else {
        WdaStream::create(path)
    };
    stream.ok().map_or(std::ptr::null_mut(), |stream| {
        Box::into_raw(Box::new(stream))
    })
}

#[no_mangle]
pub unsafe extern "C" fn t4c_wda_close(stream: *mut WdaStream) {
    if !stream.is_null() {
        drop(unsafe { Box::from_raw(stream) });
    }
}

#[no_mangle]
pub unsafe extern "C" fn t4c_wda_remaining(stream: *mut WdaStream, output: *mut u64) -> i32 {
    let (Some(stream), Some(output)) = (unsafe { stream.as_mut() }, unsafe { output.as_mut() })
    else {
        return 0;
    };
    match stream.remaining() {
        Ok(size) => {
            *output = size;
            1
        }
        Err(_) => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn t4c_wda_read(
    stream: *mut WdaStream,
    data: *mut u8,
    size: usize,
    mask: *const [u8; MASK_LENGTH],
) -> i32 {
    let (Some(stream), Some(mask)) = (unsafe { stream.as_mut() }, unsafe { mask.as_ref() }) else {
        return 0;
    };
    if size == 0 {
        return 1;
    }
    if data.is_null() || size > isize::MAX as usize {
        return 0;
    }
    let mut buffer = [0; BLOCK_SIZE];
    let mut copied = 0;
    while copied < size {
        let length = (size - copied).min(buffer.len());
        let next = &mut buffer[..length];
        if stream.read(next, mask).is_err() {
            return 0;
        }
        // The destination may be uninitialized storage owned by the caller.
        unsafe { std::ptr::copy_nonoverlapping(next.as_ptr(), data.add(copied), length) };
        copied += length;
    }
    1
}

#[no_mangle]
pub unsafe extern "C" fn t4c_wda_write(
    stream: *mut WdaStream,
    data: *const u8,
    size: usize,
    mask: *const [u8; MASK_LENGTH],
) -> i32 {
    let (Some(stream), Some(mask)) = (unsafe { stream.as_mut() }, unsafe { mask.as_ref() }) else {
        return 0;
    };
    if size == 0 {
        return 1;
    }
    if data.is_null() || size > isize::MAX as usize {
        return 0;
    }
    let data = unsafe { std::slice::from_raw_parts(data, size) };
    i32::from(stream.write(data, mask).is_ok())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn legacy_mask() -> [u8; MASK_LENGTH] {
        let mut seed = 23422_u64;
        let mut last = 0;
        std::array::from_fn(|_| {
            seed = seed.wrapping_mul(725472321).wrapping_add(1);
            let mut value = (seed >> 16) as u8;
            if value == last {
                seed = seed.wrapping_mul(725472321).wrapping_add(1);
                value = (seed >> 16) as u8;
            }
            last = value;
            value
        })
    }

    #[test]
    fn reads_wda_header_and_handles_stream_boundaries() {
        let mask = legacy_mask();
        assert_eq!(&mask[..8], &[225, 196, 155, 27, 192, 198, 48, 197]);
        // Synthetic read-only WDA v1 header encrypted with the legacy table.
        let mut header = [70, 200, 154, 27, 193];
        transform(&mut header, &mask, 0);
        assert_eq!(header, [0xa7, 0x0c, 1, 0, 1]);

        let path = std::env::temp_dir().join(format!("t4c-wda-test-{}", std::process::id()));
        let _cleanup = RemoveFile(path.clone());
        let data = (0..20_001)
            .map(|index| (index % 251) as u8)
            .collect::<Vec<_>>();
        let mut writer = WdaStream::create(&path).unwrap();
        writer.write(&header, &mask).unwrap();
        writer.write(&data, &mask).unwrap();
        drop(writer);

        let on_disk = std::fs::read(&path).unwrap();
        assert_eq!(&on_disk[..5], &[70, 200, 154, 27, 193]);
        for (index, byte) in data.iter().enumerate() {
            assert_eq!(on_disk[index + 5], byte ^ mask[(index + 5) % MASK_LENGTH]);
        }
        let mut reader = WdaStream::open(&path).unwrap();
        let mut read_header = [0; 5];
        reader.read(&mut read_header, &mask).unwrap();
        assert_eq!(read_header, header);
        assert_eq!(reader.remaining().unwrap(), data.len() as u64);
        let mut decoded = vec![0; data.len()];
        for chunk in decoded.chunks_mut(271) {
            reader.read(chunk, &mask).unwrap();
        }
        assert_eq!(decoded, data);
        assert_eq!(reader.remaining().unwrap(), 0);
        assert_eq!(
            reader.read(&mut [0], &mask).unwrap_err().kind(),
            io::ErrorKind::UnexpectedEof
        );
    }

    struct RemoveFile(std::path::PathBuf);

    impl Drop for RemoveFile {
        fn drop(&mut self) {
            let _ = std::fs::remove_file(&self.0);
        }
    }
}
