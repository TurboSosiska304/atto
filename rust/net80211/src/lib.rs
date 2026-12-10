/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

/*
 * Build as no_std for bare-metal targets. Host tests/builds use std.
 * The kernel target is x86_64-unknown-none (target_os = "none").
 */
#![cfg_attr(all(not(test), target_os = "none"), no_std)]

#[cfg(all(not(test), target_os = "none"))]
#[panic_handler]
fn panic_handler(_info: &core::panic::PanicInfo<'_>) -> ! {
    loop {}
}

pub const NET80211_VERSION: u32 = 1;

pub const NET80211_OK: i32 = 0;
pub const NET80211_ERR_INVAL: i32 = -1;
pub const NET80211_ERR_TRUNC: i32 = -2;
pub const NET80211_ERR_RANGE: i32 = -3;
pub const NET80211_ERR_STATE: i32 = -4;

pub const NET80211_HDR_LEN: usize = 24;
pub const NET80211_ADDR_LEN: usize = 6;

pub const NET80211_FC_TYPE_MGMT: u16 = 0x0000;
pub const NET80211_FC_SUBTYPE_BEACON: u16 = 0x0080;
pub const NET80211_FC_SUBTYPE_PROBE_REQ: u16 = 0x0040;
pub const NET80211_FC_SUBTYPE_PROBE_RESP: u16 = 0x0050;
pub const NET80211_FC_SUBTYPE_AUTH: u16 = 0x00b0;
pub const NET80211_FC_SUBTYPE_ASSOC_REQ: u16 = 0x0000;
pub const NET80211_FC_SUBTYPE_ASSOC_RESP: u16 = 0x0010;

pub const NET80211_IE_SSID: u8 = 0;
pub const NET80211_IE_RATES: u8 = 1;
pub const NET80211_IE_DS_PARAM: u8 = 3;
pub const NET80211_IE_RSN: u8 = 48;

pub const NET80211_SCAN_IDLE: u32 = 0;
pub const NET80211_SCAN_SCANNING: u32 = 1;
pub const NET80211_SCAN_FOUND: u32 = 2;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Net80211Hdr {
    pub frame_control: u16,
    pub duration: u16,
    pub addr1: [u8; NET80211_ADDR_LEN],
    pub addr2: [u8; NET80211_ADDR_LEN],
    pub addr3: [u8; NET80211_ADDR_LEN],
    pub seq_ctrl: u16,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Net80211Ie {
    pub id: u8,
    pub len: u8,
    pub offset: u16,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Net80211BeaconInfo {
    pub timestamp: [u8; 8],
    pub beacon_interval: u16,
    pub capability: u16,
    pub ssid_offset: u16,
    pub ssid_len: u8,
    pub has_ssid: u8,
    pub has_rates: u8,
    pub has_ds: u8,
    pub has_rsn: u8,
    pub ds_channel: u8,
    pub rates_offset: u16,
    pub rates_len: u8,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Net80211ScanState {
    pub state: u32,
    pub last_frame_control: u16,
    pub last_seq_ctrl: u16,
    pub ssid_len: u8,
    pub ssid: [u8; 32],
    pub bssid: [u8; NET80211_ADDR_LEN],
    pub channel: u8,
    pub has_rsn: u8,
}

impl Default for Net80211ScanState {
    fn default() -> Self {
        Self {
            state: NET80211_SCAN_IDLE,
            last_frame_control: 0,
            last_seq_ctrl: 0,
            ssid_len: 0,
            ssid: [0; 32],
            bssid: [0; NET80211_ADDR_LEN],
            channel: 0,
            has_rsn: 0,
        }
    }
}

fn read_u16_le(buf: &[u8], off: usize) -> Option<u16> {
    if off + 2 > buf.len() {
        return None;
    }
    Some(u16::from_le_bytes([buf[off], buf[off + 1]]))
}

fn write_u16_le(buf: &mut [u8], off: usize, value: u16) -> i32 {
    if off + 2 > buf.len() {
        return NET80211_ERR_TRUNC;
    }
    let bytes = value.to_le_bytes();
    buf[off] = bytes[0];
    buf[off + 1] = bytes[1];
    NET80211_OK
}

fn copy_fixed<const N: usize>(src: &[u8], off: usize) -> Option<[u8; N]> {
    if off + N > src.len() {
        return None;
    }
    let mut out = [0u8; N];
    let mut i = 0usize;
    while i < N {
        out[i] = src[off + i];
        i += 1;
    }
    Some(out)
}

#[no_mangle]
pub extern "C" fn net80211_rust_version() -> u32 {
    NET80211_VERSION
}

#[no_mangle]
pub extern "C" fn net80211_parse_header(
    frame: *const u8,
    len: usize,
    out: *mut Net80211Hdr,
) -> i32 {
    if frame.is_null() || out.is_null() {
        return NET80211_ERR_INVAL;
    }
    if len < NET80211_HDR_LEN {
        return NET80211_ERR_TRUNC;
    }
    /* SAFETY: caller provides a valid frame buffer of at least len bytes and
     * a valid out pointer; we only read len bytes and write one struct. */
    let buf = unsafe { core::slice::from_raw_parts(frame, len) };
    let Some(frame_control) = read_u16_le(buf, 0) else {
        return NET80211_ERR_TRUNC;
    };
    let Some(duration) = read_u16_le(buf, 2) else {
        return NET80211_ERR_TRUNC;
    };
    let Some(addr1) = copy_fixed::<6>(buf, 4) else {
        return NET80211_ERR_TRUNC;
    };
    let Some(addr2) = copy_fixed::<6>(buf, 10) else {
        return NET80211_ERR_TRUNC;
    };
    let Some(addr3) = copy_fixed::<6>(buf, 16) else {
        return NET80211_ERR_TRUNC;
    };
    let Some(seq_ctrl) = read_u16_le(buf, 22) else {
        return NET80211_ERR_TRUNC;
    };
    let hdr = Net80211Hdr {
        frame_control,
        duration,
        addr1,
        addr2,
        addr3,
        seq_ctrl,
    };
    /* SAFETY: out is non-null and points to writable storage for Net80211Hdr. */
    unsafe {
        *out = hdr;
    }
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_build_header(buf: *mut u8, cap: usize, hdr: *const Net80211Hdr) -> i32 {
    if buf.is_null() || hdr.is_null() {
        return NET80211_ERR_INVAL;
    }
    if cap < NET80211_HDR_LEN {
        return NET80211_ERR_TRUNC;
    }
    /* SAFETY: caller provides a writable buffer of at least cap bytes and a
     * valid hdr pointer. */
    let out = unsafe { core::slice::from_raw_parts_mut(buf, cap) };
    let h = unsafe { &*hdr };
    let rc = write_u16_le(out, 0, h.frame_control);
    if rc != NET80211_OK {
        return rc;
    }
    let rc = write_u16_le(out, 2, h.duration);
    if rc != NET80211_OK {
        return rc;
    }
    out[4..10].copy_from_slice(&h.addr1);
    out[10..16].copy_from_slice(&h.addr2);
    out[16..22].copy_from_slice(&h.addr3);
    let rc = write_u16_le(out, 22, h.seq_ctrl);
    if rc != NET80211_OK {
        return rc;
    }
    NET80211_HDR_LEN as i32
}

/*
 * Iterate one IE at `*offset` inside `ies[0..ies_len]`.
 * Returns 1 when an IE was produced, 0 when iteration is complete,
 * or a negative error code on malformed/truncated input.
 */
#[no_mangle]
pub extern "C" fn net80211_ie_next(
    ies: *const u8,
    ies_len: usize,
    offset: *mut usize,
    out_id: *mut u8,
    out_len: *mut u8,
    out_data_off: *mut usize,
) -> i32 {
    if ies.is_null()
        || offset.is_null()
        || out_id.is_null()
        || out_len.is_null()
        || out_data_off.is_null()
    {
        return NET80211_ERR_INVAL;
    }
    /* SAFETY: pointers are validated non-null; caller owns the buffers. */
    let pos = unsafe { *offset };
    if pos == ies_len {
        return 0;
    }
    if pos > ies_len {
        return NET80211_ERR_INVAL;
    }
    if pos + 2 > ies_len {
        return NET80211_ERR_TRUNC;
    }
    let buf = unsafe { core::slice::from_raw_parts(ies, ies_len) };
    let id = buf[pos];
    let ie_len = buf[pos + 1] as usize;
    let data_off = pos + 2;
    if data_off + ie_len > ies_len {
        return NET80211_ERR_TRUNC;
    }
    unsafe {
        *out_id = id;
        *out_len = ie_len as u8;
        *out_data_off = data_off;
        *offset = data_off + ie_len;
    }
    1
}

const MGMT_FIXED_LEN: usize = 12;

#[no_mangle]
pub extern "C" fn net80211_parse_beacon(
    frame: *const u8,
    len: usize,
    out: *mut Net80211BeaconInfo,
) -> i32 {
    if frame.is_null() || out.is_null() {
        return NET80211_ERR_INVAL;
    }
    if len < NET80211_HDR_LEN + MGMT_FIXED_LEN {
        return NET80211_ERR_TRUNC;
    }
    /* SAFETY: caller provides a valid frame buffer of at least len bytes. */
    let buf = unsafe { core::slice::from_raw_parts(frame, len) };
    let mut info = Net80211BeaconInfo::default();
    let fixed_off = NET80211_HDR_LEN;
    let mut i = 0usize;
    while i < 8 {
        info.timestamp[i] = buf[fixed_off + i];
        i += 1;
    }
    let Some(beacon_interval) = read_u16_le(buf, fixed_off + 8) else {
        return NET80211_ERR_TRUNC;
    };
    let Some(capability) = read_u16_le(buf, fixed_off + 10) else {
        return NET80211_ERR_TRUNC;
    };
    info.beacon_interval = beacon_interval;
    info.capability = capability;

    let ies_off = fixed_off + MGMT_FIXED_LEN;
    let mut pos = ies_off;
    while pos < len {
        if pos + 2 > len {
            return NET80211_ERR_TRUNC;
        }
        let id = buf[pos];
        let ie_len = buf[pos + 1] as usize;
        let data_off = pos + 2;
        if data_off + ie_len > len {
            return NET80211_ERR_TRUNC;
        }
        match id {
            NET80211_IE_SSID => {
                if info.has_ssid == 0 {
                    info.has_ssid = 1;
                    info.ssid_offset = data_off as u16;
                    info.ssid_len = ie_len as u8;
                }
            }
            NET80211_IE_RATES => {
                if info.has_rates == 0 {
                    info.has_rates = 1;
                    info.rates_offset = data_off as u16;
                    info.rates_len = ie_len as u8;
                }
            }
            NET80211_IE_DS_PARAM => {
                if ie_len >= 1 {
                    info.has_ds = 1;
                    info.ds_channel = buf[data_off];
                }
            }
            NET80211_IE_RSN => {
                info.has_rsn = 1;
            }
            _ => {}
        }
        pos = data_off + ie_len;
    }

    /* SAFETY: out is non-null and writable. */
    unsafe {
        *out = info;
    }
    NET80211_OK
}

fn build_mgmt_header(
    out: &mut [u8],
    frame_control: u16,
    addr1: &[u8; 6],
    addr2: &[u8; 6],
    addr3: &[u8; 6],
    seq_ctrl: u16,
) -> i32 {
    if out.len() < NET80211_HDR_LEN {
        return NET80211_ERR_TRUNC;
    }
    let hdr = Net80211Hdr {
        frame_control,
        duration: 0,
        addr1: *addr1,
        addr2: *addr2,
        addr3: *addr3,
        seq_ctrl,
    };
    let rc = write_u16_le(out, 0, hdr.frame_control);
    if rc != NET80211_OK {
        return rc;
    }
    let rc = write_u16_le(out, 2, hdr.duration);
    if rc != NET80211_OK {
        return rc;
    }
    out[4..10].copy_from_slice(&hdr.addr1);
    out[10..16].copy_from_slice(&hdr.addr2);
    out[16..22].copy_from_slice(&hdr.addr3);
    write_u16_le(out, 22, hdr.seq_ctrl)
}

fn put_ie(out: &mut [u8], off: usize, id: u8, data: &[u8]) -> i32 {
    if data.len() > 255 {
        return NET80211_ERR_INVAL;
    }
    if off + 2 + data.len() > out.len() {
        return NET80211_ERR_TRUNC;
    }
    out[off] = id;
    out[off + 1] = data.len() as u8;
    out[off + 2..off + 2 + data.len()].copy_from_slice(data);
    (2 + data.len()) as i32
}

/* SAFETY: caller guarantees ptr is valid for len bytes. */
unsafe fn slice_from_raw<'a>(ptr: *const u8, len: usize) -> Result<&'a [u8], i32> {
    if ptr.is_null() {
        if len == 0 {
            return Ok(&[]);
        }
        return Err(NET80211_ERR_INVAL);
    }
    Ok(core::slice::from_raw_parts(ptr, len))
}

#[no_mangle]
pub extern "C" fn net80211_build_probe_request(
    buf: *mut u8,
    cap: usize,
    dst: *const u8,
    src: *const u8,
    bssid: *const u8,
    seq_ctrl: u16,
    ssid: *const u8,
    ssid_len: usize,
    rates: *const u8,
    rates_len: usize,
) -> i32 {
    if buf.is_null() || dst.is_null() || src.is_null() || bssid.is_null() {
        return NET80211_ERR_INVAL;
    }
    if ssid_len > 32 {
        return NET80211_ERR_INVAL;
    }
    /* SAFETY: pointers validated; caller owns buffers. */
    let out = unsafe { core::slice::from_raw_parts_mut(buf, cap) };
    let dst_bytes: [u8; 6] =
        match unsafe { copy_fixed::<6>(core::slice::from_raw_parts(dst, 6), 0) } {
            Some(v) => v,
            None => return NET80211_ERR_INVAL,
        };
    let src_bytes: [u8; 6] =
        match unsafe { copy_fixed::<6>(core::slice::from_raw_parts(src, 6), 0) } {
            Some(v) => v,
            None => return NET80211_ERR_INVAL,
        };
    let bssid_bytes: [u8; 6] =
        match unsafe { copy_fixed::<6>(core::slice::from_raw_parts(bssid, 6), 0) } {
            Some(v) => v,
            None => return NET80211_ERR_INVAL,
        };
    let ssid_bytes = match unsafe { slice_from_raw(ssid, ssid_len) } {
        Ok(v) => v,
        Err(e) => return e,
    };
    let rates_bytes = match unsafe { slice_from_raw(rates, rates_len) } {
        Ok(v) => v,
        Err(e) => return e,
    };

    let rc = build_mgmt_header(
        out,
        NET80211_FC_SUBTYPE_PROBE_REQ,
        &dst_bytes,
        &src_bytes,
        &bssid_bytes,
        seq_ctrl,
    );
    if rc != NET80211_OK {
        return rc;
    }
    let mut pos = NET80211_HDR_LEN;
    let n = put_ie(out, pos, NET80211_IE_SSID, ssid_bytes);
    if n < 0 {
        return n;
    }
    pos += n as usize;
    let n = put_ie(out, pos, NET80211_IE_RATES, rates_bytes);
    if n < 0 {
        return n;
    }
    pos += n as usize;
    pos as i32
}

#[no_mangle]
pub extern "C" fn net80211_build_auth_request(
    buf: *mut u8,
    cap: usize,
    dst: *const u8,
    src: *const u8,
    bssid: *const u8,
    seq_ctrl: u16,
) -> i32 {
    if buf.is_null() || dst.is_null() || src.is_null() || bssid.is_null() {
        return NET80211_ERR_INVAL;
    }
    /* SAFETY: pointers validated; caller owns buffers. */
    let out = unsafe { core::slice::from_raw_parts_mut(buf, cap) };
    let dst_bytes: [u8; 6] =
        match unsafe { copy_fixed::<6>(core::slice::from_raw_parts(dst, 6), 0) } {
            Some(v) => v,
            None => return NET80211_ERR_INVAL,
        };
    let src_bytes: [u8; 6] =
        match unsafe { copy_fixed::<6>(core::slice::from_raw_parts(src, 6), 0) } {
            Some(v) => v,
            None => return NET80211_ERR_INVAL,
        };
    let bssid_bytes: [u8; 6] =
        match unsafe { copy_fixed::<6>(core::slice::from_raw_parts(bssid, 6), 0) } {
            Some(v) => v,
            None => return NET80211_ERR_INVAL,
        };

    let rc = build_mgmt_header(
        out,
        NET80211_FC_SUBTYPE_AUTH,
        &dst_bytes,
        &src_bytes,
        &bssid_bytes,
        seq_ctrl,
    );
    if rc != NET80211_OK {
        return rc;
    }
    let mut pos = NET80211_HDR_LEN;
    /* Open System auth: algorithm=0, transaction seq=1, status=0. */
    let rc = write_u16_le(out, pos, 0);
    if rc != NET80211_OK {
        return rc;
    }
    pos += 2;
    let rc = write_u16_le(out, pos, 1);
    if rc != NET80211_OK {
        return rc;
    }
    pos += 2;
    let rc = write_u16_le(out, pos, 0);
    if rc != NET80211_OK {
        return rc;
    }
    pos += 2;
    pos as i32
}

#[no_mangle]
pub extern "C" fn net80211_build_assoc_request(
    buf: *mut u8,
    cap: usize,
    dst: *const u8,
    src: *const u8,
    bssid: *const u8,
    seq_ctrl: u16,
    capability: u16,
    listen_interval: u16,
    ssid: *const u8,
    ssid_len: usize,
    rates: *const u8,
    rates_len: usize,
    rsn: *const u8,
    rsn_len: usize,
) -> i32 {
    if buf.is_null() || dst.is_null() || src.is_null() || bssid.is_null() {
        return NET80211_ERR_INVAL;
    }
    if ssid_len > 32 {
        return NET80211_ERR_INVAL;
    }
    /* SAFETY: pointers validated; caller owns buffers. */
    let out = unsafe { core::slice::from_raw_parts_mut(buf, cap) };
    let dst_bytes: [u8; 6] =
        match unsafe { copy_fixed::<6>(core::slice::from_raw_parts(dst, 6), 0) } {
            Some(v) => v,
            None => return NET80211_ERR_INVAL,
        };
    let src_bytes: [u8; 6] =
        match unsafe { copy_fixed::<6>(core::slice::from_raw_parts(src, 6), 0) } {
            Some(v) => v,
            None => return NET80211_ERR_INVAL,
        };
    let bssid_bytes: [u8; 6] =
        match unsafe { copy_fixed::<6>(core::slice::from_raw_parts(bssid, 6), 0) } {
            Some(v) => v,
            None => return NET80211_ERR_INVAL,
        };
    let ssid_bytes = match unsafe { slice_from_raw(ssid, ssid_len) } {
        Ok(v) => v,
        Err(e) => return e,
    };
    let rates_bytes = match unsafe { slice_from_raw(rates, rates_len) } {
        Ok(v) => v,
        Err(e) => return e,
    };
    let rsn_bytes = match unsafe { slice_from_raw(rsn, rsn_len) } {
        Ok(v) => v,
        Err(e) => return e,
    };

    let rc = build_mgmt_header(
        out,
        NET80211_FC_SUBTYPE_ASSOC_REQ,
        &dst_bytes,
        &src_bytes,
        &bssid_bytes,
        seq_ctrl,
    );
    if rc != NET80211_OK {
        return rc;
    }
    let mut pos = NET80211_HDR_LEN;
    let rc = write_u16_le(out, pos, capability);
    if rc != NET80211_OK {
        return rc;
    }
    pos += 2;
    let rc = write_u16_le(out, pos, listen_interval);
    if rc != NET80211_OK {
        return rc;
    }
    pos += 2;

    let n = put_ie(out, pos, NET80211_IE_SSID, ssid_bytes);
    if n < 0 {
        return n;
    }
    pos += n as usize;
    let n = put_ie(out, pos, NET80211_IE_RATES, rates_bytes);
    if n < 0 {
        return n;
    }
    pos += n as usize;
    if rsn_len > 0 {
        let n = put_ie(out, pos, NET80211_IE_RSN, rsn_bytes);
        if n < 0 {
            return n;
        }
        pos += n as usize;
    }
    pos as i32
}

#[no_mangle]
pub extern "C" fn net80211_scan_init(state: *mut Net80211ScanState) -> i32 {
    if state.is_null() {
        return NET80211_ERR_INVAL;
    }
    /* SAFETY: caller provides valid writable state pointer. */
    unsafe {
        *state = Net80211ScanState::default();
    }
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_scan_start(state: *mut Net80211ScanState) -> i32 {
    if state.is_null() {
        return NET80211_ERR_INVAL;
    }
    /* SAFETY: caller provides valid writable state pointer. */
    let st = unsafe { &mut *state };
    if st.state != NET80211_SCAN_IDLE && st.state != NET80211_SCAN_FOUND {
        return NET80211_ERR_STATE;
    }
    st.state = NET80211_SCAN_SCANNING;
    st.last_frame_control = 0;
    st.last_seq_ctrl = 0;
    st.ssid_len = 0;
    st.ssid = [0; 32];
    st.bssid = [0; NET80211_ADDR_LEN];
    st.channel = 0;
    st.has_rsn = 0;
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_scan_state(state: *const Net80211ScanState) -> u32 {
    if state.is_null() {
        return NET80211_SCAN_IDLE;
    }
    /* SAFETY: caller provides valid readable state pointer. */
    unsafe { (*state).state }
}

fn is_beacon_or_probe_resp(frame_control: u16) -> bool {
    frame_control == NET80211_FC_SUBTYPE_BEACON || frame_control == NET80211_FC_SUBTYPE_PROBE_RESP
}

#[no_mangle]
pub extern "C" fn net80211_scan_feed(
    state: *mut Net80211ScanState,
    frame: *const u8,
    len: usize,
) -> i32 {
    if state.is_null() || frame.is_null() {
        return NET80211_ERR_INVAL;
    }
    /* SAFETY: caller provides valid pointers. */
    let st = unsafe { &mut *state };
    if st.state != NET80211_SCAN_SCANNING {
        return NET80211_ERR_STATE;
    }
    let mut hdr = Net80211Hdr::default();
    let rc = net80211_parse_header(frame, len, &mut hdr as *mut Net80211Hdr);
    if rc != NET80211_OK {
        return rc;
    }
    if !is_beacon_or_probe_resp(hdr.frame_control) {
        return NET80211_OK;
    }

    let mut info = Net80211BeaconInfo::default();
    let rc = net80211_parse_beacon(frame, len, &mut info as *mut Net80211BeaconInfo);
    if rc != NET80211_OK {
        return rc;
    }

    st.last_frame_control = hdr.frame_control;
    st.last_seq_ctrl = hdr.seq_ctrl;
    st.bssid = hdr.addr3;
    st.has_rsn = info.has_rsn;
    st.channel = info.ds_channel;
    st.ssid_len = 0;
    st.ssid = [0; 32];
    if info.has_ssid != 0 {
        let copy_len = core::cmp::min(info.ssid_len as usize, 32);
        let start = info.ssid_offset as usize;
        if start + copy_len <= len {
            /* SAFETY: frame is valid for len bytes. */
            let buf = unsafe { core::slice::from_raw_parts(frame, len) };
            let mut i = 0usize;
            while i < copy_len {
                st.ssid[i] = buf[start + i];
                i += 1;
            }
            st.ssid_len = copy_len as u8;
        }
    }
    st.state = NET80211_SCAN_FOUND;
    NET80211_OK
}

#[cfg(test)]
mod tests {
    use super::*;
    extern crate std;
    use std::vec;
    use std::vec::Vec;

    fn sample_hdr() -> Net80211Hdr {
        Net80211Hdr {
            frame_control: NET80211_FC_SUBTYPE_BEACON,
            duration: 0,
            addr1: [0xff, 0xff, 0xff, 0xff, 0xff, 0xff],
            addr2: [0x02, 0x11, 0x22, 0x33, 0x44, 0x55],
            addr3: [0x02, 0x11, 0x22, 0x33, 0x44, 0x55],
            seq_ctrl: 0x10,
        }
    }

    #[test]
    fn version_is_one() {
        assert_eq!(net80211_rust_version(), 1);
    }

    #[test]
    fn header_round_trip() {
        let hdr = sample_hdr();
        let mut buf = [0u8; NET80211_HDR_LEN];
        let rc = net80211_build_header(buf.as_mut_ptr(), buf.len(), &hdr as *const Net80211Hdr);
        assert_eq!(rc, NET80211_HDR_LEN as i32);

        let mut out = Net80211Hdr::default();
        let rc = net80211_parse_header(buf.as_ptr(), buf.len(), &mut out as *mut Net80211Hdr);
        assert_eq!(rc, NET80211_OK);
        assert_eq!(out, hdr);
    }

    #[test]
    fn header_parse_truncated() {
        let buf = [0u8; NET80211_HDR_LEN - 1];
        let mut out = Net80211Hdr::default();
        let rc = net80211_parse_header(buf.as_ptr(), buf.len(), &mut out as *mut Net80211Hdr);
        assert_eq!(rc, NET80211_ERR_TRUNC);
    }

    #[test]
    fn header_build_truncated() {
        let hdr = sample_hdr();
        let mut buf = [0u8; NET80211_HDR_LEN - 1];
        let rc = net80211_build_header(buf.as_mut_ptr(), buf.len(), &hdr as *const Net80211Hdr);
        assert_eq!(rc, NET80211_ERR_TRUNC);
    }

    #[test]
    fn header_parse_null() {
        let mut out = Net80211Hdr::default();
        let rc = net80211_parse_header(core::ptr::null(), 0, &mut out as *mut Net80211Hdr);
        assert_eq!(rc, NET80211_ERR_INVAL);
    }

    #[test]
    fn ie_iteration_basic() {
        let ies: [u8; 8] = [0, 3, b'f', b'o', b'o', 3, 1, 6];
        let mut off = 0usize;
        let mut id = 0u8;
        let mut ilen = 0u8;
        let mut data_off = 0usize;

        let rc = net80211_ie_next(
            ies.as_ptr(),
            ies.len(),
            &mut off,
            &mut id,
            &mut ilen,
            &mut data_off,
        );
        assert_eq!(rc, 1);
        assert_eq!(id, 0);
        assert_eq!(ilen, 3);
        assert_eq!(data_off, 2);
        assert_eq!(&ies[data_off..data_off + ilen as usize], b"foo");

        let rc = net80211_ie_next(
            ies.as_ptr(),
            ies.len(),
            &mut off,
            &mut id,
            &mut ilen,
            &mut data_off,
        );
        assert_eq!(rc, 1);
        assert_eq!(id, 3);
        assert_eq!(ilen, 1);
        assert_eq!(ies[data_off], 6);

        let rc = net80211_ie_next(
            ies.as_ptr(),
            ies.len(),
            &mut off,
            &mut id,
            &mut ilen,
            &mut data_off,
        );
        assert_eq!(rc, 0);
    }

    #[test]
    fn ie_iteration_truncated() {
        let ies: [u8; 4] = [0, 3, b'a', b'b'];
        let mut off = 0usize;
        let mut id = 0u8;
        let mut ilen = 0u8;
        let mut data_off = 0usize;
        let rc = net80211_ie_next(
            ies.as_ptr(),
            ies.len(),
            &mut off,
            &mut id,
            &mut ilen,
            &mut data_off,
        );
        assert_eq!(rc, NET80211_ERR_TRUNC);
    }

    #[test]
    fn ie_iteration_bounds() {
        let ies: [u8; 2] = [1, 0];
        let mut off = 3usize;
        let mut id = 0u8;
        let mut ilen = 0u8;
        let mut data_off = 0usize;
        let rc = net80211_ie_next(
            ies.as_ptr(),
            ies.len(),
            &mut off,
            &mut id,
            &mut ilen,
            &mut data_off,
        );
        assert_eq!(rc, NET80211_ERR_INVAL);
    }

    fn make_beacon(ssid: &[u8], channel: u8, with_rsn: bool) -> Vec<u8> {
        let mut frame = vec![0u8; NET80211_HDR_LEN + 12];
        let hdr = Net80211Hdr {
            frame_control: NET80211_FC_SUBTYPE_BEACON,
            duration: 0,
            addr1: [0xff; 6],
            addr2: [0x00, 0x11, 0x22, 0x33, 0x44, 0x55],
            addr3: [0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb],
            seq_ctrl: 0x0030,
        };
        let rc = net80211_build_header(frame.as_mut_ptr(), frame.len(), &hdr as *const Net80211Hdr);
        assert_eq!(rc, NET80211_HDR_LEN as i32);
        /* timestamp */
        for i in 0..8 {
            frame[NET80211_HDR_LEN + i] = i as u8;
        }
        /* beacon interval 100 TU */
        frame[NET80211_HDR_LEN + 8] = 100;
        frame[NET80211_HDR_LEN + 9] = 0;
        /* capability */
        frame[NET80211_HDR_LEN + 10] = 0x01;
        frame[NET80211_HDR_LEN + 11] = 0x04;

        frame.push(NET80211_IE_SSID);
        frame.push(ssid.len() as u8);
        frame.extend_from_slice(ssid);
        frame.push(NET80211_IE_RATES);
        frame.push(2);
        frame.extend_from_slice(&[0x82, 0x84]);
        frame.push(NET80211_IE_DS_PARAM);
        frame.push(1);
        frame.push(channel);
        if with_rsn {
            frame.push(NET80211_IE_RSN);
            frame.push(2);
            frame.extend_from_slice(&[0x01, 0x00]);
        }
        frame
    }

    #[test]
    fn parse_beacon_info() {
        let frame = make_beacon(b"atto", 11, true);
        let mut info = Net80211BeaconInfo::default();
        let rc = net80211_parse_beacon(
            frame.as_ptr(),
            frame.len(),
            &mut info as *mut Net80211BeaconInfo,
        );
        assert_eq!(rc, NET80211_OK);
        assert_eq!(info.beacon_interval, 100);
        assert_eq!(info.capability, 0x0401);
        assert_eq!(info.has_ssid, 1);
        assert_eq!(info.ssid_len, 4);
        assert_eq!(
            &frame[info.ssid_offset as usize..info.ssid_offset as usize + 4],
            b"atto"
        );
        assert_eq!(info.has_rates, 1);
        assert_eq!(info.has_ds, 1);
        assert_eq!(info.ds_channel, 11);
        assert_eq!(info.has_rsn, 1);
    }

    #[test]
    fn parse_beacon_truncated() {
        let frame = make_beacon(b"x", 1, false);
        let mut info = Net80211BeaconInfo::default();
        let rc = net80211_parse_beacon(
            frame.as_ptr(),
            NET80211_HDR_LEN + 11,
            &mut info as *mut Net80211BeaconInfo,
        );
        assert_eq!(rc, NET80211_ERR_TRUNC);
    }

    #[test]
    fn parse_beacon_malformed_ie() {
        let mut frame = make_beacon(b"atto", 1, false);
        // Corrupt last IE length to overflow frame.
        let last_len_index = frame.len() - 2;
        frame[last_len_index] = 10;
        let mut info = Net80211BeaconInfo::default();
        let rc = net80211_parse_beacon(
            frame.as_ptr(),
            frame.len(),
            &mut info as *mut Net80211BeaconInfo,
        );
        assert_eq!(rc, NET80211_ERR_TRUNC);
    }

    #[test]
    fn build_probe_request_round_trip() {
        let mut buf = [0u8; 128];
        let dst = [0xffu8; 6];
        let src = [0x02, 0x03, 0x04, 0x05, 0x06, 0x07];
        let bssid = [0xffu8; 6];
        let ssid = b"myssid";
        let rates = [0x82u8, 0x84, 0x8b, 0x96];
        let rc = net80211_build_probe_request(
            buf.as_mut_ptr(),
            buf.len(),
            dst.as_ptr(),
            src.as_ptr(),
            bssid.as_ptr(),
            0x20,
            ssid.as_ptr(),
            ssid.len(),
            rates.as_ptr(),
            rates.len(),
        );
        assert!(rc > 0);
        let len = rc as usize;
        let mut hdr = Net80211Hdr::default();
        let rc = net80211_parse_header(buf.as_ptr(), len, &mut hdr as *mut Net80211Hdr);
        assert_eq!(rc, NET80211_OK);
        assert_eq!(hdr.frame_control, NET80211_FC_SUBTYPE_PROBE_REQ);
        assert_eq!(hdr.addr1, dst);
        assert_eq!(hdr.addr2, src);
        assert_eq!(hdr.addr3, bssid);
        assert_eq!(hdr.seq_ctrl, 0x20);

        // Walk IEs.
        let mut off = NET80211_HDR_LEN;
        let mut id = 0u8;
        let mut ilen = 0u8;
        let mut data_off = 0usize;
        let rc = net80211_ie_next(
            buf.as_ptr(),
            len,
            &mut off,
            &mut id,
            &mut ilen,
            &mut data_off,
        );
        assert_eq!(rc, 1);
        assert_eq!(id, NET80211_IE_SSID);
        assert_eq!(&buf[data_off..data_off + ilen as usize], ssid);
        let rc = net80211_ie_next(
            buf.as_ptr(),
            len,
            &mut off,
            &mut id,
            &mut ilen,
            &mut data_off,
        );
        assert_eq!(rc, 1);
        assert_eq!(id, NET80211_IE_RATES);
        assert_eq!(&buf[data_off..data_off + ilen as usize], &rates);
        let rc = net80211_ie_next(
            buf.as_ptr(),
            len,
            &mut off,
            &mut id,
            &mut ilen,
            &mut data_off,
        );
        assert_eq!(rc, 0);
    }

    #[test]
    fn build_auth_request_open() {
        let mut buf = [0u8; 64];
        let dst = [0x10u8, 0x20, 0x30, 0x40, 0x50, 0x60];
        let src = [0x01u8, 0x02, 0x03, 0x04, 0x05, 0x06];
        let rc = net80211_build_auth_request(
            buf.as_mut_ptr(),
            buf.len(),
            dst.as_ptr(),
            src.as_ptr(),
            dst.as_ptr(),
            0x40,
        );
        assert_eq!(rc, (NET80211_HDR_LEN + 6) as i32);
        let mut hdr = Net80211Hdr::default();
        let rc2 = net80211_parse_header(buf.as_ptr(), rc as usize, &mut hdr as *mut Net80211Hdr);
        assert_eq!(rc2, NET80211_OK);
        assert_eq!(hdr.frame_control, NET80211_FC_SUBTYPE_AUTH);
        // auth alg = 0, seq = 1, status = 0
        assert_eq!(
            &buf[NET80211_HDR_LEN..NET80211_HDR_LEN + 6],
            &[0, 0, 1, 0, 0, 0]
        );
    }

    #[test]
    fn build_assoc_request_has_rsn_placeholder() {
        let mut buf = [0u8; 256];
        let ap = [0xaau8; 6];
        let sta = [0xbbu8; 6];
        let ssid = b"net";
        let rates = [0x82u8, 0x84];
        let rsn_placeholder = [0x01u8, 0x00, 0x00, 0x0f, 0xac, 0x04];
        let rc = net80211_build_assoc_request(
            buf.as_mut_ptr(),
            buf.len(),
            ap.as_ptr(),
            sta.as_ptr(),
            ap.as_ptr(),
            0x50,
            0x0001,
            10,
            ssid.as_ptr(),
            ssid.len(),
            rates.as_ptr(),
            rates.len(),
            rsn_placeholder.as_ptr(),
            rsn_placeholder.len(),
        );
        assert!(rc > 0);
        let len = rc as usize;
        let mut hdr = Net80211Hdr::default();
        assert_eq!(
            net80211_parse_header(buf.as_ptr(), len, &mut hdr as *mut Net80211Hdr),
            NET80211_OK
        );
        assert_eq!(hdr.frame_control, NET80211_FC_SUBTYPE_ASSOC_REQ);
        // fixed params
        assert_eq!(
            u16::from_le_bytes([buf[NET80211_HDR_LEN], buf[NET80211_HDR_LEN + 1]]),
            0x0001
        );
        assert_eq!(
            u16::from_le_bytes([buf[NET80211_HDR_LEN + 2], buf[NET80211_HDR_LEN + 3]]),
            10
        );
        // find RSN IE
        let mut off = NET80211_HDR_LEN + 4;
        let mut found_rsn = false;
        loop {
            let mut id = 0u8;
            let mut ilen = 0u8;
            let mut data_off = 0usize;
            let r = net80211_ie_next(
                buf.as_ptr(),
                len,
                &mut off,
                &mut id,
                &mut ilen,
                &mut data_off,
            );
            if r == 0 {
                break;
            }
            assert_eq!(r, 1);
            if id == NET80211_IE_RSN {
                found_rsn = true;
                assert_eq!(&buf[data_off..data_off + ilen as usize], &rsn_placeholder);
            }
        }
        assert!(found_rsn);
    }

    #[test]
    fn scan_state_transitions() {
        let mut st = Net80211ScanState::default();
        assert_eq!(
            net80211_scan_state(&st as *const Net80211ScanState),
            NET80211_SCAN_IDLE
        );

        assert_eq!(
            net80211_scan_start(&mut st as *mut Net80211ScanState),
            NET80211_OK
        );
        assert_eq!(
            net80211_scan_state(&st as *const Net80211ScanState),
            NET80211_SCAN_SCANNING
        );

        // Feed a non-matching frame (assoc request) - should remain scanning.
        let mut bad = [0u8; NET80211_HDR_LEN + 12];
        let hdr = Net80211Hdr {
            frame_control: NET80211_FC_SUBTYPE_ASSOC_REQ,
            duration: 0,
            addr1: [0; 6],
            addr2: [0; 6],
            addr3: [0; 6],
            seq_ctrl: 0,
        };
        assert_eq!(
            net80211_build_header(bad.as_mut_ptr(), bad.len(), &hdr as *const Net80211Hdr),
            NET80211_HDR_LEN as i32
        );
        let rc = net80211_scan_feed(&mut st as *mut Net80211ScanState, bad.as_ptr(), bad.len());
        assert_eq!(rc, NET80211_OK);
        assert_eq!(
            net80211_scan_state(&st as *const Net80211ScanState),
            NET80211_SCAN_SCANNING
        );

        // Feed a beacon.
        let frame = make_beacon(b"atto-net", 6, true);
        let rc = net80211_scan_feed(
            &mut st as *mut Net80211ScanState,
            frame.as_ptr(),
            frame.len(),
        );
        assert_eq!(rc, NET80211_OK);
        assert_eq!(
            net80211_scan_state(&st as *const Net80211ScanState),
            NET80211_SCAN_FOUND
        );
        assert_eq!(st.ssid_len, 8);
        assert_eq!(&st.ssid[..8], b"atto-net");
        assert_eq!(st.bssid, [0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb]);
        assert_eq!(st.channel, 6);
        assert_eq!(st.has_rsn, 1);

        // Start again from Found.
        assert_eq!(
            net80211_scan_start(&mut st as *mut Net80211ScanState),
            NET80211_OK
        );
        assert_eq!(
            net80211_scan_state(&st as *const Net80211ScanState),
            NET80211_SCAN_SCANNING
        );

        // Feeding when idle is invalid.
        let mut st2 = Net80211ScanState::default();
        let rc = net80211_scan_feed(
            &mut st2 as *mut Net80211ScanState,
            frame.as_ptr(),
            frame.len(),
        );
        assert_eq!(rc, NET80211_ERR_STATE);
    }
}
