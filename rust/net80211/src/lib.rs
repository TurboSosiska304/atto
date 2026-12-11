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

/* --- Stage 2: STA management state machine --- */

pub const NET80211_STA_IDLE: u32 = 0;
pub const NET80211_STA_SCANNING: u32 = 1;
pub const NET80211_STA_FOUND: u32 = 2;
pub const NET80211_STA_AUTHENTICATING: u32 = 3;
pub const NET80211_STA_AUTHENTICATED: u32 = 4;
pub const NET80211_STA_ASSOCIATING: u32 = 5;
pub const NET80211_STA_ASSOCIATED: u32 = 6;
pub const NET80211_STA_FAILED: u32 = 7;

pub const NET80211_SCAN_MAX_RESULTS: usize = 4;
pub const NET80211_REASON_NONE: i32 = 0;
pub const NET80211_REASON_TIMEOUT: i32 = 1;
pub const NET80211_REASON_AUTH_REJECT: i32 = 2;
pub const NET80211_REASON_ASSOC_REJECT: i32 = 3;
pub const NET80211_REASON_BAD_FRAME: i32 = 4;
pub const NET80211_REASON_NO_SELECTION: i32 = 5;
pub const NET80211_REASON_DEAUTH: i32 = 6;
pub const NET80211_REASON_DISASSOC: i32 = 7;
pub const NET80211_REASON_BAD_RSN: i32 = 8;

pub const NET80211_STA_EVENT_NONE: u32 = 0;
pub const NET80211_STA_EVENT_SCAN_RESULT: u32 = 1;
pub const NET80211_STA_EVENT_SCAN_DONE: u32 = 2;
pub const NET80211_STA_EVENT_AUTH_OK: u32 = 3;
pub const NET80211_STA_EVENT_ASSOC_OK: u32 = 4;
pub const NET80211_STA_EVENT_DEAUTH: u32 = 5;
pub const NET80211_STA_EVENT_DISASSOC: u32 = 6;
pub const NET80211_STA_EVENT_TIMEOUT: u32 = 7;
pub const NET80211_STA_EVENT_RETRY: u32 = 8;

pub const NET80211_FC_SUBTYPE_DEAUTH: u16 = 0x00c0;
pub const NET80211_FC_SUBTYPE_DISASSOC: u16 = 0x00a0;
pub const NET80211_FC_SUBTYPE_REASSOC_REQ: u16 = 0x0020;
pub const NET80211_FC_SUBTYPE_REASSOC_RESP: u16 = 0x0030;

#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Net80211ScanResult {
    pub bssid: [u8; NET80211_ADDR_LEN],
    pub ssid: [u8; 32],
    pub ssid_len: u8,
    pub channel: u8,
    pub has_rsn: u8,
    pub rssi: i8,
    pub capability: u16,
    pub used: u8,
    pub _pad2: [u8; 3],
}

impl Default for Net80211ScanResult {
    fn default() -> Self {
        Self {
            bssid: [0; NET80211_ADDR_LEN],
            ssid: [0; 32],
            ssid_len: 0,
            channel: 0,
            has_rsn: 0,
            rssi: 0,
            capability: 0,
            used: 0,
            _pad2: [0; 3],
        }
    }
}

#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Net80211Sta {
    pub state: u32,
    pub reason: i32,
    pub selected: i16,
    pub scan_count: u8,
    pub _pad: u8,
    pub timeout_ms: u32,
    pub elapsed_ms: u32,
    pub local: [u8; NET80211_ADDR_LEN],
    pub bssid: [u8; NET80211_ADDR_LEN],
    pub ssid: [u8; 32],
    pub ssid_len: u8,
    pub channel: u8,
    pub has_rsn: u8,
    pub _pad2: u8,
    pub capability: u16,
    pub listen_interval: u16,
    pub last_seq_ctrl: u16,
    pub _pad3: u16,
    pub results: [Net80211ScanResult; NET80211_SCAN_MAX_RESULTS],
    pub event: u32,
    pub retry_count: u8,
    pub retry_limit: u8,
    pub dwell_ms: u16,
    pub last_rssi: i8,
    pub _pad4: [u8; 3],
}

impl Default for Net80211Sta {
    fn default() -> Self {
        Self {
            state: NET80211_STA_IDLE,
            reason: NET80211_REASON_NONE,
            selected: -1,
            scan_count: 0,
            _pad: 0,
            timeout_ms: 0,
            elapsed_ms: 0,
            local: [0; NET80211_ADDR_LEN],
            bssid: [0; NET80211_ADDR_LEN],
            ssid: [0; 32],
            ssid_len: 0,
            channel: 0,
            has_rsn: 0,
            _pad2: 0,
            capability: 0,
            listen_interval: 10,
            last_seq_ctrl: 0,
            _pad3: 0,
            results: [Net80211ScanResult::default(); NET80211_SCAN_MAX_RESULTS],
            event: NET80211_STA_EVENT_NONE,
            retry_count: 0,
            retry_limit: 0,
            dwell_ms: 0,
            last_rssi: 0,
            _pad4: [0; 3],
        }
    }
}

#[no_mangle]
pub extern "C" fn net80211_sta_init(sta: *mut Net80211Sta) -> i32 {
    if sta.is_null() {
        return NET80211_ERR_INVAL;
    }
    /* SAFETY: caller provides valid writable STA state. */
    unsafe {
        *sta = Net80211Sta::default();
    }
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_sta_state(sta: *const Net80211Sta) -> u32 {
    if sta.is_null() {
        return NET80211_STA_IDLE;
    }
    /* SAFETY: caller provides valid readable STA state. */
    unsafe { (*sta).state }
}

#[no_mangle]
pub extern "C" fn net80211_sta_reason(sta: *const Net80211Sta) -> i32 {
    if sta.is_null() {
        return NET80211_REASON_NONE;
    }
    /* SAFETY: caller provides valid readable STA state. */
    unsafe { (*sta).reason }
}

#[no_mangle]
pub extern "C" fn net80211_sta_scan_start(sta: *mut Net80211Sta, timeout_ms: u32) -> i32 {
    if sta.is_null() {
        return NET80211_ERR_INVAL;
    }
    /* SAFETY: caller provides valid writable STA state. */
    let st = unsafe { &mut *sta };
    st.state = NET80211_STA_SCANNING;
    st.reason = NET80211_REASON_NONE;
    st.selected = -1;
    st.scan_count = 0;
    st.timeout_ms = timeout_ms;
    st.elapsed_ms = 0;
    st.event = NET80211_STA_EVENT_NONE;
    st.retry_count = 0;
    st.dwell_ms = 0;
    st.last_rssi = 0;
    st.results = [Net80211ScanResult::default(); NET80211_SCAN_MAX_RESULTS];
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_sta_set_retry_limit(sta: *mut Net80211Sta, limit: u8) -> i32 {
    if sta.is_null() {
        return NET80211_ERR_INVAL;
    }
    unsafe {
        (*sta).retry_limit = limit;
    }
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_sta_event(sta: *const Net80211Sta) -> u32 {
    if sta.is_null() {
        return NET80211_STA_EVENT_NONE;
    }
    unsafe { (*sta).event }
}

#[no_mangle]
pub extern "C" fn net80211_sta_clear_event(sta: *mut Net80211Sta) -> i32 {
    if sta.is_null() {
        return NET80211_ERR_INVAL;
    }
    unsafe {
        (*sta).event = NET80211_STA_EVENT_NONE;
    }
    NET80211_OK
}

fn sta_add_result(
    st: &mut Net80211Sta,
    hdr: &Net80211Hdr,
    info: &Net80211BeaconInfo,
    frame: &[u8],
    rssi: i8,
) {
    let mut idx: Option<usize> = None;
    let mut i = 0usize;
    while i < NET80211_SCAN_MAX_RESULTS {
        let r = &st.results[i];
        if r.used != 0 && r.bssid == hdr.addr3 {
            idx = Some(i);
            break;
        }
        i += 1;
    }
    if idx.is_none() {
        let mut i = 0usize;
        while i < NET80211_SCAN_MAX_RESULTS {
            if st.results[i].used == 0 {
                idx = Some(i);
                break;
            }
            i += 1;
        }
    }
    let Some(slot) = idx else {
        return;
    };
    let r = &mut st.results[slot];
    r.used = 1;
    r.bssid = hdr.addr3;
    r.capability = info.capability;
    r.has_rsn = info.has_rsn;
    r.channel = info.ds_channel;
    r.rssi = rssi;
    r.ssid_len = 0;
    r.ssid = [0; 32];
    if info.has_ssid != 0 {
        let copy_len = core::cmp::min(info.ssid_len as usize, 32);
        let start = info.ssid_offset as usize;
        if start + copy_len <= frame.len() {
            let mut j = 0usize;
            while j < copy_len {
                r.ssid[j] = frame[start + j];
                j += 1;
            }
            r.ssid_len = copy_len as u8;
        }
    }
    let mut count = 0u8;
    let mut i = 0usize;
    while i < NET80211_SCAN_MAX_RESULTS {
        if st.results[i].used != 0 {
            count += 1;
        }
        i += 1;
    }
    st.scan_count = count;
}

fn sta_scan_feed_inner(st: &mut Net80211Sta, frame: &[u8], rssi: i8) -> i32 {
    if st.state != NET80211_STA_SCANNING && st.state != NET80211_STA_FOUND {
        return NET80211_ERR_STATE;
    }
    let mut hdr = Net80211Hdr::default();
    let rc = net80211_parse_header(frame.as_ptr(), frame.len(), &mut hdr as *mut Net80211Hdr);
    if rc != NET80211_OK {
        return rc;
    }
    if !is_beacon_or_probe_resp(hdr.frame_control) {
        return NET80211_OK;
    }
    let mut info = Net80211BeaconInfo::default();
    let rc = net80211_parse_beacon(
        frame.as_ptr(),
        frame.len(),
        &mut info as *mut Net80211BeaconInfo,
    );
    if rc != NET80211_OK {
        return rc;
    }
    sta_add_result(st, &hdr, &info, frame, rssi);
    st.last_rssi = rssi;
    st.state = NET80211_STA_FOUND;
    st.event = NET80211_STA_EVENT_SCAN_RESULT;
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_sta_scan_feed(
    sta: *mut Net80211Sta,
    frame: *const u8,
    len: usize,
) -> i32 {
    if sta.is_null() || frame.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &mut *sta };
    let buf = unsafe { core::slice::from_raw_parts(frame, len) };
    sta_scan_feed_inner(st, buf, 0)
}

#[no_mangle]
pub extern "C" fn net80211_sta_scan_feed_rssi(
    sta: *mut Net80211Sta,
    frame: *const u8,
    len: usize,
    rssi: i8,
) -> i32 {
    if sta.is_null() || frame.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &mut *sta };
    let buf = unsafe { core::slice::from_raw_parts(frame, len) };
    sta_scan_feed_inner(st, buf, rssi)
}

#[no_mangle]
pub extern "C" fn net80211_sta_scan_count(sta: *const Net80211Sta) -> u8 {
    if sta.is_null() {
        return 0;
    }
    /* SAFETY: caller provides valid readable STA state. */
    unsafe { (*sta).scan_count }
}

#[no_mangle]
pub extern "C" fn net80211_sta_scan_result(
    sta: *const Net80211Sta,
    index: u8,
    out: *mut Net80211ScanResult,
) -> i32 {
    if sta.is_null() || out.is_null() {
        return NET80211_ERR_INVAL;
    }
    /* SAFETY: caller provides valid pointers. */
    let st = unsafe { &*sta };
    let idx = index as usize;
    if idx >= NET80211_SCAN_MAX_RESULTS || st.results[idx].used == 0 {
        return NET80211_ERR_RANGE;
    }
    unsafe {
        *out = st.results[idx];
    }
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_sta_select(sta: *mut Net80211Sta, index: u8) -> i32 {
    if sta.is_null() {
        return NET80211_ERR_INVAL;
    }
    /* SAFETY: caller provides valid writable STA state. */
    let st = unsafe { &mut *sta };
    if st.state != NET80211_STA_FOUND {
        return NET80211_ERR_STATE;
    }
    let idx = index as usize;
    if idx >= NET80211_SCAN_MAX_RESULTS || st.results[idx].used == 0 {
        return NET80211_ERR_RANGE;
    }
    let r = st.results[idx];
    st.selected = index as i16;
    st.bssid = r.bssid;
    st.ssid = r.ssid;
    st.ssid_len = r.ssid_len;
    st.channel = r.channel;
    st.has_rsn = r.has_rsn;
    st.capability = r.capability;
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_sta_begin_auth(sta: *mut Net80211Sta, timeout_ms: u32) -> i32 {
    if sta.is_null() {
        return NET80211_ERR_INVAL;
    }
    /* SAFETY: caller provides valid writable STA state. */
    let st = unsafe { &mut *sta };
    if st.state != NET80211_STA_FOUND {
        return NET80211_ERR_STATE;
    }
    if st.selected < 0 {
        st.reason = NET80211_REASON_NO_SELECTION;
        return NET80211_ERR_STATE;
    }
    st.state = NET80211_STA_AUTHENTICATING;
    st.timeout_ms = timeout_ms;
    st.elapsed_ms = 0;
    st.reason = NET80211_REASON_NONE;
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_sta_begin_assoc(
    sta: *mut Net80211Sta,
    timeout_ms: u32,
    listen_interval: u16,
) -> i32 {
    if sta.is_null() {
        return NET80211_ERR_INVAL;
    }
    /* SAFETY: caller provides valid writable STA state. */
    let st = unsafe { &mut *sta };
    if st.state != NET80211_STA_AUTHENTICATED {
        return NET80211_ERR_STATE;
    }
    st.state = NET80211_STA_ASSOCIATING;
    st.timeout_ms = timeout_ms;
    st.elapsed_ms = 0;
    st.listen_interval = listen_interval;
    st.reason = NET80211_REASON_NONE;
    NET80211_OK
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Net80211AuthResp {
    pub algorithm: u16,
    pub seq_num: u16,
    pub status_code: u16,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Net80211AssocResp {
    pub capability: u16,
    pub status_code: u16,
    pub aid: u16,
}

#[no_mangle]
pub extern "C" fn net80211_parse_auth_resp(
    frame: *const u8,
    len: usize,
    out: *mut Net80211AuthResp,
) -> i32 {
    if frame.is_null() || out.is_null() {
        return NET80211_ERR_INVAL;
    }
    if len < NET80211_HDR_LEN + 6 {
        return NET80211_ERR_TRUNC;
    }
    /* SAFETY: caller provides valid frame buffer. */
    let buf = unsafe { core::slice::from_raw_parts(frame, len) };
    let off = NET80211_HDR_LEN;
    let algorithm = match read_u16_le(buf, off) {
        Some(v) => v,
        None => return NET80211_ERR_TRUNC,
    };
    let seq_num = match read_u16_le(buf, off + 2) {
        Some(v) => v,
        None => return NET80211_ERR_TRUNC,
    };
    let status_code = match read_u16_le(buf, off + 4) {
        Some(v) => v,
        None => return NET80211_ERR_TRUNC,
    };
    unsafe {
        *out = Net80211AuthResp {
            algorithm,
            seq_num,
            status_code,
        };
    }
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_parse_assoc_resp(
    frame: *const u8,
    len: usize,
    out: *mut Net80211AssocResp,
) -> i32 {
    if frame.is_null() || out.is_null() {
        return NET80211_ERR_INVAL;
    }
    if len < NET80211_HDR_LEN + 6 {
        return NET80211_ERR_TRUNC;
    }
    /* SAFETY: caller provides valid frame buffer. */
    let buf = unsafe { core::slice::from_raw_parts(frame, len) };
    let off = NET80211_HDR_LEN;
    let capability = match read_u16_le(buf, off) {
        Some(v) => v,
        None => return NET80211_ERR_TRUNC,
    };
    let status_code = match read_u16_le(buf, off + 2) {
        Some(v) => v,
        None => return NET80211_ERR_TRUNC,
    };
    let aid = match read_u16_le(buf, off + 4) {
        Some(v) => v,
        None => return NET80211_ERR_TRUNC,
    };
    unsafe {
        *out = Net80211AssocResp {
            capability,
            status_code,
            aid,
        };
    }
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_sta_feed_auth(
    sta: *mut Net80211Sta,
    frame: *const u8,
    len: usize,
) -> i32 {
    if sta.is_null() || frame.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &mut *sta };
    if st.state != NET80211_STA_AUTHENTICATING {
        return NET80211_ERR_STATE;
    }
    let mut hdr = Net80211Hdr::default();
    let rc = net80211_parse_header(frame, len, &mut hdr as *mut Net80211Hdr);
    if rc != NET80211_OK {
        return rc;
    }
    if hdr.frame_control != NET80211_FC_SUBTYPE_AUTH {
        return NET80211_OK;
    }
    if hdr.addr3 != st.bssid {
        return NET80211_OK;
    }
    let mut resp = Net80211AuthResp::default();
    let rc = net80211_parse_auth_resp(frame, len, &mut resp as *mut Net80211AuthResp);
    if rc != NET80211_OK {
        return rc;
    }
    if resp.status_code != 0 || resp.seq_num != 2 {
        st.state = NET80211_STA_FAILED;
        st.reason = NET80211_REASON_AUTH_REJECT;
        st.event = NET80211_STA_EVENT_NONE;
        return NET80211_OK;
    }
    st.state = NET80211_STA_AUTHENTICATED;
    st.reason = NET80211_REASON_NONE;
    st.event = NET80211_STA_EVENT_AUTH_OK;
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_sta_feed_assoc(
    sta: *mut Net80211Sta,
    frame: *const u8,
    len: usize,
) -> i32 {
    if sta.is_null() || frame.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &mut *sta };
    if st.state != NET80211_STA_ASSOCIATING {
        return NET80211_ERR_STATE;
    }
    let mut hdr = Net80211Hdr::default();
    let rc = net80211_parse_header(frame, len, &mut hdr as *mut Net80211Hdr);
    if rc != NET80211_OK {
        return rc;
    }
    if hdr.frame_control != NET80211_FC_SUBTYPE_ASSOC_RESP {
        return NET80211_OK;
    }
    if hdr.addr3 != st.bssid {
        return NET80211_OK;
    }
    let mut resp = Net80211AssocResp::default();
    let rc = net80211_parse_assoc_resp(frame, len, &mut resp as *mut Net80211AssocResp);
    if rc != NET80211_OK {
        return rc;
    }
    if resp.status_code != 0 {
        st.state = NET80211_STA_FAILED;
        st.reason = NET80211_REASON_ASSOC_REJECT;
        st.event = NET80211_STA_EVENT_NONE;
        return NET80211_OK;
    }
    st.state = NET80211_STA_ASSOCIATED;
    st.reason = NET80211_REASON_NONE;
    st.event = NET80211_STA_EVENT_ASSOC_OK;
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_sta_tick(sta: *mut Net80211Sta, delta_ms: u32) -> i32 {
    if sta.is_null() {
        return NET80211_ERR_INVAL;
    }
    /* SAFETY: caller provides valid writable STA state. */
    let st = unsafe { &mut *sta };
    st.event = NET80211_STA_EVENT_NONE;
    if st.state == NET80211_STA_SCANNING
        || st.state == NET80211_STA_AUTHENTICATING
        || st.state == NET80211_STA_ASSOCIATING
    {
        st.elapsed_ms = st.elapsed_ms.saturating_add(delta_ms);
        if st.timeout_ms != 0 && st.elapsed_ms >= st.timeout_ms {
            if st.retry_count < st.retry_limit {
                st.retry_count += 1;
                st.elapsed_ms = 0;
                st.event = NET80211_STA_EVENT_RETRY;
            } else {
                st.state = NET80211_STA_FAILED;
                st.reason = NET80211_REASON_TIMEOUT;
                st.event = NET80211_STA_EVENT_TIMEOUT;
            }
        }
    }
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_sta_scan_done(sta: *mut Net80211Sta) -> i32 {
    if sta.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &mut *sta };
    if st.state != NET80211_STA_SCANNING && st.state != NET80211_STA_FOUND {
        return NET80211_ERR_STATE;
    }
    if st.scan_count == 0 {
        /* No results yet; keep scanning state but signal done event. */
        st.event = NET80211_STA_EVENT_SCAN_DONE;
        return NET80211_OK;
    }
    st.state = NET80211_STA_FOUND;
    st.event = NET80211_STA_EVENT_SCAN_DONE;
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_sta_build_probe_req(
    sta: *const Net80211Sta,
    buf: *mut u8,
    cap: usize,
    seq_ctrl: u16,
) -> i32 {
    if sta.is_null() || buf.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &*sta };
    let bcast = [0xffu8; 6];
    let rates: [u8; 4] = [0x82, 0x84, 0x8b, 0x96];
    let ssid_ptr = if st.ssid_len == 0 {
        core::ptr::null()
    } else {
        st.ssid.as_ptr()
    };
    net80211_build_probe_request(
        buf,
        cap,
        bcast.as_ptr(),
        st.local.as_ptr(),
        bcast.as_ptr(),
        seq_ctrl,
        ssid_ptr,
        st.ssid_len as usize,
        rates.as_ptr(),
        rates.len(),
    )
}

#[no_mangle]
pub extern "C" fn net80211_sta_build_auth(
    sta: *const Net80211Sta,
    buf: *mut u8,
    cap: usize,
    seq_ctrl: u16,
) -> i32 {
    if sta.is_null() || buf.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &*sta };
    if st.selected < 0 {
        return NET80211_ERR_STATE;
    }
    net80211_build_auth_request(
        buf,
        cap,
        st.bssid.as_ptr(),
        st.local.as_ptr(),
        st.bssid.as_ptr(),
        seq_ctrl,
    )
}

#[no_mangle]
pub extern "C" fn net80211_sta_build_assoc(
    sta: *const Net80211Sta,
    buf: *mut u8,
    cap: usize,
    seq_ctrl: u16,
    rsn: *const u8,
    rsn_len: usize,
) -> i32 {
    if sta.is_null() || buf.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &*sta };
    if st.selected < 0 {
        return NET80211_ERR_STATE;
    }
    let rates: [u8; 4] = [0x82, 0x84, 0x8b, 0x96];
    net80211_build_assoc_request(
        buf,
        cap,
        st.bssid.as_ptr(),
        st.local.as_ptr(),
        st.bssid.as_ptr(),
        seq_ctrl,
        st.capability,
        st.listen_interval,
        st.ssid.as_ptr(),
        st.ssid_len as usize,
        rates.as_ptr(),
        rates.len(),
        rsn,
        rsn_len,
    )
}

#[no_mangle]
pub extern "C" fn net80211_build_reassoc_request(
    buf: *mut u8,
    cap: usize,
    dst: *const u8,
    src: *const u8,
    bssid: *const u8,
    seq_ctrl: u16,
    capability: u16,
    listen_interval: u16,
    current_ap: *const u8,
    ssid: *const u8,
    ssid_len: usize,
    rates: *const u8,
    rates_len: usize,
    rsn: *const u8,
    rsn_len: usize,
) -> i32 {
    if buf.is_null() || dst.is_null() || src.is_null() || bssid.is_null() || current_ap.is_null() {
        return NET80211_ERR_INVAL;
    }
    if ssid_len > 32 {
        return NET80211_ERR_INVAL;
    }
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
    let cur_bytes: [u8; 6] =
        match unsafe { copy_fixed::<6>(core::slice::from_raw_parts(current_ap, 6), 0) } {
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
        NET80211_FC_SUBTYPE_REASSOC_REQ,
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
    if pos + 6 > out.len() {
        return NET80211_ERR_TRUNC;
    }
    out[pos..pos + 6].copy_from_slice(&cur_bytes);
    pos += 6;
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
pub extern "C" fn net80211_sta_build_reassoc(
    sta: *const Net80211Sta,
    buf: *mut u8,
    cap: usize,
    seq_ctrl: u16,
    current_ap: *const u8,
    rsn: *const u8,
    rsn_len: usize,
) -> i32 {
    if sta.is_null() || buf.is_null() || current_ap.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &*sta };
    if st.selected < 0 {
        return NET80211_ERR_STATE;
    }
    let rates: [u8; 4] = [0x82, 0x84, 0x8b, 0x96];
    net80211_build_reassoc_request(
        buf,
        cap,
        st.bssid.as_ptr(),
        st.local.as_ptr(),
        st.bssid.as_ptr(),
        seq_ctrl,
        st.capability,
        st.listen_interval,
        current_ap,
        st.ssid.as_ptr(),
        st.ssid_len as usize,
        rates.as_ptr(),
        rates.len(),
        rsn,
        rsn_len,
    )
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Net80211DeauthInfo {
    pub reason_code: u16,
}

#[no_mangle]
pub extern "C" fn net80211_parse_deauth(
    frame: *const u8,
    len: usize,
    out: *mut Net80211DeauthInfo,
) -> i32 {
    if frame.is_null() || out.is_null() {
        return NET80211_ERR_INVAL;
    }
    if len < NET80211_HDR_LEN + 2 {
        return NET80211_ERR_TRUNC;
    }
    let buf = unsafe { core::slice::from_raw_parts(frame, len) };
    let reason_code = match read_u16_le(buf, NET80211_HDR_LEN) {
        Some(v) => v,
        None => return NET80211_ERR_TRUNC,
    };
    unsafe {
        *out = Net80211DeauthInfo { reason_code };
    }
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_sta_feed_deauth(
    sta: *mut Net80211Sta,
    frame: *const u8,
    len: usize,
) -> i32 {
    if sta.is_null() || frame.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &mut *sta };
    let mut hdr = Net80211Hdr::default();
    let rc = net80211_parse_header(frame, len, &mut hdr as *mut Net80211Hdr);
    if rc != NET80211_OK {
        return rc;
    }
    if hdr.frame_control != NET80211_FC_SUBTYPE_DEAUTH {
        return NET80211_OK;
    }
    if st.bssid != [0u8; 6] && hdr.addr3 != st.bssid {
        return NET80211_OK;
    }
    let mut info = Net80211DeauthInfo::default();
    let rc = net80211_parse_deauth(frame, len, &mut info as *mut Net80211DeauthInfo);
    if rc != NET80211_OK {
        return rc;
    }
    st.state = NET80211_STA_FAILED;
    st.reason = NET80211_REASON_DEAUTH;
    st.event = NET80211_STA_EVENT_DEAUTH;
    let _ = info;
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_sta_feed_disassoc(
    sta: *mut Net80211Sta,
    frame: *const u8,
    len: usize,
) -> i32 {
    if sta.is_null() || frame.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &mut *sta };
    let mut hdr = Net80211Hdr::default();
    let rc = net80211_parse_header(frame, len, &mut hdr as *mut Net80211Hdr);
    if rc != NET80211_OK {
        return rc;
    }
    if hdr.frame_control != NET80211_FC_SUBTYPE_DISASSOC {
        return NET80211_OK;
    }
    if st.bssid != [0u8; 6] && hdr.addr3 != st.bssid {
        return NET80211_OK;
    }
    if len < NET80211_HDR_LEN + 2 {
        return NET80211_ERR_TRUNC;
    }
    st.state = NET80211_STA_FAILED;
    st.reason = NET80211_REASON_DISASSOC;
    st.event = NET80211_STA_EVENT_DISASSOC;
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_sta_feed_reassoc_resp(
    sta: *mut Net80211Sta,
    frame: *const u8,
    len: usize,
) -> i32 {
    if sta.is_null() || frame.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &mut *sta };
    if st.state != NET80211_STA_ASSOCIATING {
        return NET80211_ERR_STATE;
    }
    let mut hdr = Net80211Hdr::default();
    let rc = net80211_parse_header(frame, len, &mut hdr as *mut Net80211Hdr);
    if rc != NET80211_OK {
        return rc;
    }
    if hdr.frame_control != NET80211_FC_SUBTYPE_REASSOC_RESP {
        return NET80211_OK;
    }
    if hdr.addr3 != st.bssid {
        return NET80211_OK;
    }
    let mut resp = Net80211AssocResp::default();
    let rc = net80211_parse_assoc_resp(frame, len, &mut resp as *mut Net80211AssocResp);
    if rc != NET80211_OK {
        return rc;
    }
    if resp.status_code != 0 {
        st.state = NET80211_STA_FAILED;
        st.reason = NET80211_REASON_ASSOC_REJECT;
        st.event = NET80211_STA_EVENT_NONE;
        return NET80211_OK;
    }
    st.state = NET80211_STA_ASSOCIATED;
    st.reason = NET80211_REASON_NONE;
    st.event = NET80211_STA_EVENT_ASSOC_OK;
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_validate_rsn_ie(data: *const u8, len: usize) -> i32 {
    if data.is_null() || len < 2 {
        return NET80211_ERR_INVAL;
    }
    let buf = unsafe { core::slice::from_raw_parts(data, len) };
    /* version */
    let ver = u16::from_le_bytes([buf[0], buf[1]]);
    if ver != 1 {
        return NET80211_ERR_INVAL;
    }
    if len < 8 {
        return NET80211_ERR_TRUNC;
    }
    /* group cipher suite at [2..6] - accept any, skip */
    let mut pos = 8usize;
    let pc_count = u16::from_le_bytes([buf[6], buf[7]]) as usize;
    if pc_count == 0 || pc_count > 4 {
        return NET80211_ERR_INVAL;
    }
    let pc_bytes = pc_count * 4;
    if pos + pc_bytes + 2 > len {
        return NET80211_ERR_TRUNC;
    }
    /* check for CCMP (00-0F-AC:4) */
    let mut has_ccmp = false;
    let mut i = 0usize;
    while i < pc_count {
        let off = pos + i * 4;
        if buf[off] == 0x00 && buf[off + 1] == 0x0f && buf[off + 2] == 0xac && buf[off + 3] == 4 {
            has_ccmp = true;
        }
        i += 1;
    }
    if !has_ccmp {
        return NET80211_ERR_INVAL;
    }
    pos += pc_bytes;
    let akm_count = u16::from_le_bytes([buf[pos], buf[pos + 1]]) as usize;
    pos += 2;
    if akm_count == 0 || akm_count > 4 {
        return NET80211_ERR_INVAL;
    }
    if pos + akm_count * 4 > len {
        return NET80211_ERR_TRUNC;
    }
    let mut has_psk = false;
    let mut i = 0usize;
    while i < akm_count {
        let off = pos + i * 4;
        if buf[off] == 0x00 && buf[off + 1] == 0x0f && buf[off + 2] == 0xac && buf[off + 3] == 2 {
            has_psk = true;
        }
        i += 1;
    }
    if !has_psk {
        return NET80211_ERR_INVAL;
    }
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_validate_ht_ie(data: *const u8, len: usize) -> i32 {
    if data.is_null() {
        return NET80211_ERR_INVAL;
    }
    /* HT Capabilities element payload is 26 bytes. */
    if len < 26 {
        return NET80211_ERR_TRUNC;
    }
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_validate_qos_ie(id: u8, data: *const u8, len: usize) -> i32 {
    if data.is_null() && len != 0 {
        return NET80211_ERR_INVAL;
    }
    /* QoS Capability: id 46, len 1. WMM info/param: vendor id 221. */
    if id == 46 {
        return if len == 1 {
            NET80211_OK
        } else {
            NET80211_ERR_INVAL
        };
    }
    if id == 221 {
        if len < 4 {
            return NET80211_ERR_TRUNC;
        }
        let buf = unsafe { core::slice::from_raw_parts(data, len) };
        /* Microsoft OUI 00:50:F2 type 2 (WMM) */
        if buf[0] == 0x00 && buf[1] == 0x50 && buf[2] == 0xf2 && buf[3] == 2 {
            return NET80211_OK;
        }
        return NET80211_ERR_INVAL;
    }
    NET80211_ERR_INVAL
}

#[no_mangle]
pub extern "C" fn net80211_sta_set_local(sta: *mut Net80211Sta, local: *const u8) -> i32 {
    if sta.is_null() || local.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &mut *sta };
    let b = unsafe { core::slice::from_raw_parts(local, 6) };
    st.local.copy_from_slice(b);
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_sta_set_ssid(
    sta: *mut Net80211Sta,
    ssid: *const u8,
    ssid_len: usize,
) -> i32 {
    if sta.is_null() || (ssid.is_null() && ssid_len != 0) || ssid_len > 32 {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &mut *sta };
    st.ssid = [0; 32];
    if ssid_len > 0 {
        let b = unsafe { core::slice::from_raw_parts(ssid, ssid_len) };
        st.ssid[..ssid_len].copy_from_slice(b);
    }
    st.ssid_len = ssid_len as u8;
    NET80211_OK
}
/* --- Stage 2: EAPOL/WPA2 4-way handshake leaf --- */

pub const NET80211_EAPOL_TYPE_KEY: u8 = 3;
pub const NET80211_EAPOL_DESC_RSN: u8 = 2;

pub const NET80211_KEY_INFO_ACK: u16 = 1 << 7;
pub const NET80211_KEY_INFO_MIC: u16 = 1 << 8;
pub const NET80211_KEY_INFO_SECURE: u16 = 1 << 9;
pub const NET80211_KEY_INFO_INSTALL: u16 = 1 << 6;
pub const NET80211_KEY_INFO_PAIRWISE: u16 = 1 << 3;

pub const NET80211_WPA_IDLE: u32 = 0;
pub const NET80211_WPA_WAIT_MSG1: u32 = 1;
pub const NET80211_WPA_WAIT_MSG3: u32 = 2;
pub const NET80211_WPA_COMPLETE: u32 = 3;
pub const NET80211_WPA_FAILED: u32 = 4;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Net80211EapolKeyFrame {
    pub version: u8,
    pub packet_type: u8,
    pub body_len: u16,
    pub descriptor_type: u8,
    pub key_info: u16,
    pub key_length: u16,
    pub replay_counter: [u8; 8],
    pub key_nonce: [u8; 32],
    pub key_iv: [u8; 16],
    pub key_rsc: [u8; 8],
    pub key_id: [u8; 8],
    pub key_mic: [u8; 16],
    pub key_data_len: u16,
}

pub const NET80211_EAPOL_HDR_LEN: usize = 4;
pub const NET80211_EAPOL_KEY_MIN_LEN: usize = 95; /* desc..key_data_len without data */

#[no_mangle]
pub extern "C" fn net80211_eapol_parse(
    frame: *const u8,
    len: usize,
    out: *mut Net80211EapolKeyFrame,
    key_data_off: *mut usize,
) -> i32 {
    if frame.is_null() || out.is_null() || key_data_off.is_null() {
        return NET80211_ERR_INVAL;
    }
    if len < NET80211_EAPOL_HDR_LEN + NET80211_EAPOL_KEY_MIN_LEN {
        return NET80211_ERR_TRUNC;
    }
    /* SAFETY: caller provides valid frame buffer. */
    let buf = unsafe { core::slice::from_raw_parts(frame, len) };
    let version = buf[0];
    let packet_type = buf[1];
    let body_len = u16::from_be_bytes([buf[2], buf[3]]);
    let off = NET80211_EAPOL_HDR_LEN;
    let descriptor_type = buf[off];
    let key_info = u16::from_be_bytes([buf[off + 1], buf[off + 2]]);
    let key_length = u16::from_be_bytes([buf[off + 3], buf[off + 4]]);
    let mut replay_counter = [0u8; 8];
    replay_counter.copy_from_slice(&buf[off + 5..off + 13]);
    let mut key_nonce = [0u8; 32];
    key_nonce.copy_from_slice(&buf[off + 13..off + 45]);
    let mut key_iv = [0u8; 16];
    key_iv.copy_from_slice(&buf[off + 45..off + 61]);
    let mut key_rsc = [0u8; 8];
    key_rsc.copy_from_slice(&buf[off + 61..off + 69]);
    let mut key_id = [0u8; 8];
    key_id.copy_from_slice(&buf[off + 69..off + 77]);
    let mut key_mic = [0u8; 16];
    key_mic.copy_from_slice(&buf[off + 77..off + 93]);
    let key_data_len = u16::from_be_bytes([buf[off + 93], buf[off + 94]]);
    let kd_off = off + NET80211_EAPOL_KEY_MIN_LEN;
    if kd_off + key_data_len as usize > len {
        return NET80211_ERR_TRUNC;
    }
    unsafe {
        *out = Net80211EapolKeyFrame {
            version,
            packet_type,
            body_len,
            descriptor_type,
            key_info,
            key_length,
            replay_counter,
            key_nonce,
            key_iv,
            key_rsc,
            key_id,
            key_mic,
            key_data_len,
        };
        *key_data_off = kd_off;
    }
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_eapol_build(
    buf: *mut u8,
    cap: usize,
    key: *const Net80211EapolKeyFrame,
    key_data: *const u8,
    key_data_len: usize,
) -> i32 {
    if buf.is_null() || key.is_null() {
        return NET80211_ERR_INVAL;
    }
    if key_data_len > 0 && key_data.is_null() {
        return NET80211_ERR_INVAL;
    }
    let total = NET80211_EAPOL_HDR_LEN + NET80211_EAPOL_KEY_MIN_LEN + key_data_len;
    if cap < total {
        return NET80211_ERR_TRUNC;
    }
    /* SAFETY: caller provides valid buffers. */
    let out = unsafe { core::slice::from_raw_parts_mut(buf, cap) };
    let k = unsafe { &*key };
    out[0] = k.version;
    out[1] = k.packet_type;
    let bl = k.body_len.to_be_bytes();
    out[2] = bl[0];
    out[3] = bl[1];
    let off = NET80211_EAPOL_HDR_LEN;
    out[off] = k.descriptor_type;
    let ki = k.key_info.to_be_bytes();
    out[off + 1] = ki[0];
    out[off + 2] = ki[1];
    let kl = k.key_length.to_be_bytes();
    out[off + 3] = kl[0];
    out[off + 4] = kl[1];
    out[off + 5..off + 13].copy_from_slice(&k.replay_counter);
    out[off + 13..off + 45].copy_from_slice(&k.key_nonce);
    out[off + 45..off + 61].copy_from_slice(&k.key_iv);
    out[off + 61..off + 69].copy_from_slice(&k.key_rsc);
    out[off + 69..off + 77].copy_from_slice(&k.key_id);
    out[off + 77..off + 93].copy_from_slice(&k.key_mic);
    let kd = (key_data_len as u16).to_be_bytes();
    out[off + 93] = kd[0];
    out[off + 94] = kd[1];
    if key_data_len > 0 {
        let src = unsafe { core::slice::from_raw_parts(key_data, key_data_len) };
        out[off + NET80211_EAPOL_KEY_MIN_LEN..off + NET80211_EAPOL_KEY_MIN_LEN + key_data_len]
            .copy_from_slice(src);
    }
    total as i32
}

pub type Net80211MicVerifyFn = unsafe extern "C" fn(
    ctx: *mut core::ffi::c_void,
    frame_with_zeroed_mic: *const u8,
    frame_len: usize,
    mic: *const u8,
) -> i32;

pub type Net80211KeyInstallFn = unsafe extern "C" fn(
    ctx: *mut core::ffi::c_void,
    key_data: *const u8,
    key_data_len: usize,
) -> i32;

#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Net80211WpaState {
    pub state: u32,
    pub replay_counter: [u8; 8],
    pub anonce: [u8; 32],
    pub snonce: [u8; 32],
}

impl Default for Net80211WpaState {
    fn default() -> Self {
        Self {
            state: NET80211_WPA_IDLE,
            replay_counter: [0; 8],
            anonce: [0; 32],
            snonce: [0; 32],
        }
    }
}

fn replay_counter_gt(a: &[u8; 8], b: &[u8; 8]) -> bool {
    let mut i = 0usize;
    while i < 8 {
        if a[i] != b[i] {
            return a[i] > b[i];
        }
        i += 1;
    }
    false
}

#[no_mangle]
pub extern "C" fn net80211_wpa_init(state: *mut Net80211WpaState) -> i32 {
    if state.is_null() {
        return NET80211_ERR_INVAL;
    }
    /* SAFETY: caller provides valid writable state. */
    unsafe {
        *state = Net80211WpaState::default();
    }
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_wpa_start(state: *mut Net80211WpaState) -> i32 {
    if state.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &mut *state };
    st.state = NET80211_WPA_WAIT_MSG1;
    st.replay_counter = [0; 8];
    st.anonce = [0; 32];
    st.snonce = [0; 32];
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_wpa_state(state: *const Net80211WpaState) -> u32 {
    if state.is_null() {
        return NET80211_WPA_IDLE;
    }
    unsafe { (*state).state }
}

#[no_mangle]
pub extern "C" fn net80211_wpa_rx_msg1(
    state: *mut Net80211WpaState,
    frame: *const u8,
    len: usize,
    anonce_out: *mut u8,
) -> i32 {
    if state.is_null() || frame.is_null() || anonce_out.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &mut *state };
    if st.state != NET80211_WPA_WAIT_MSG1 {
        return NET80211_ERR_STATE;
    }
    let mut key = Net80211EapolKeyFrame::default();
    let mut kd_off = 0usize;
    let rc = net80211_eapol_parse(
        frame,
        len,
        &mut key as *mut Net80211EapolKeyFrame,
        &mut kd_off,
    );
    if rc != NET80211_OK {
        return rc;
    }
    if key.packet_type != NET80211_EAPOL_TYPE_KEY || key.descriptor_type != NET80211_EAPOL_DESC_RSN
    {
        return NET80211_ERR_INVAL;
    }
    /* Msg1: ACK + Pairwise, no MIC, no Install. */
    if (key.key_info & NET80211_KEY_INFO_ACK) == 0
        || (key.key_info & NET80211_KEY_INFO_PAIRWISE) == 0
        || (key.key_info & NET80211_KEY_INFO_MIC) != 0
    {
        return NET80211_ERR_INVAL;
    }
    st.replay_counter = key.replay_counter;
    st.anonce = key.key_nonce;
    /* SAFETY: caller provides 32-byte output buffer. */
    unsafe {
        core::ptr::copy_nonoverlapping(st.anonce.as_ptr(), anonce_out, 32);
    }
    st.state = NET80211_WPA_WAIT_MSG3;
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_wpa_set_snonce(state: *mut Net80211WpaState, snonce: *const u8) -> i32 {
    if state.is_null() || snonce.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &mut *state };
    unsafe {
        core::ptr::copy_nonoverlapping(snonce, st.snonce.as_mut_ptr(), 32);
    }
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_wpa_rx_msg3(
    state: *mut Net80211WpaState,
    frame: *const u8,
    len: usize,
    verify_mic: Option<Net80211MicVerifyFn>,
    install_keys: Option<Net80211KeyInstallFn>,
    ctx: *mut core::ffi::c_void,
    scratch: *mut u8,
    scratch_cap: usize,
) -> i32 {
    if state.is_null() || frame.is_null() || scratch.is_null() {
        return NET80211_ERR_INVAL;
    }
    let Some(verify_mic_fn) = verify_mic else {
        return NET80211_ERR_INVAL;
    };
    let Some(install_keys_fn) = install_keys else {
        return NET80211_ERR_INVAL;
    };
    let st = unsafe { &mut *state };
    if st.state != NET80211_WPA_WAIT_MSG3 {
        return NET80211_ERR_STATE;
    }
    let mut key = Net80211EapolKeyFrame::default();
    let mut kd_off = 0usize;
    let rc = net80211_eapol_parse(
        frame,
        len,
        &mut key as *mut Net80211EapolKeyFrame,
        &mut kd_off,
    );
    if rc != NET80211_OK {
        return rc;
    }
    if key.packet_type != NET80211_EAPOL_TYPE_KEY || key.descriptor_type != NET80211_EAPOL_DESC_RSN
    {
        return NET80211_ERR_INVAL;
    }
    /* Msg3: ACK + MIC + Pairwise + Install */
    let need = NET80211_KEY_INFO_ACK
        | NET80211_KEY_INFO_MIC
        | NET80211_KEY_INFO_PAIRWISE
        | NET80211_KEY_INFO_INSTALL;
    if (key.key_info & need) != need {
        st.state = NET80211_WPA_FAILED;
        return NET80211_ERR_INVAL;
    }
    if !replay_counter_gt(&key.replay_counter, &st.replay_counter) {
        st.state = NET80211_WPA_FAILED;
        return NET80211_ERR_STATE;
    }
    if scratch_cap < len {
        return NET80211_ERR_TRUNC;
    }
    /* SAFETY: caller provided scratch buffer of scratch_cap bytes. */
    let tmp = unsafe { core::slice::from_raw_parts_mut(scratch, len) };
    let src = unsafe { core::slice::from_raw_parts(frame, len) };
    tmp.copy_from_slice(src);
    /* Zero MIC field in scratch copy (offset 4 + 77, 16 bytes). */
    let mic_off = NET80211_EAPOL_HDR_LEN + 77;
    let mut i = 0usize;
    while i < 16 {
        tmp[mic_off + i] = 0;
        i += 1;
    }
    /* SAFETY: callback is a C function pointer provided by caller. */
    let mic_rc = unsafe { verify_mic_fn(ctx, tmp.as_ptr(), len, key.key_mic.as_ptr()) };
    if mic_rc != 0 {
        st.state = NET80211_WPA_FAILED;
        return NET80211_ERR_INVAL;
    }

    let key_data = unsafe { frame.add(kd_off) };
    /* SAFETY: callback is a C function pointer provided by caller. */
    let install_rc = unsafe { install_keys_fn(ctx, key_data, key.key_data_len as usize) };
    if install_rc != 0 {
        st.state = NET80211_WPA_FAILED;
        return NET80211_ERR_INVAL;
    }

    st.replay_counter = key.replay_counter;
    st.state = NET80211_WPA_COMPLETE;
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_wpa_build_msg2(
    state: *const Net80211WpaState,
    buf: *mut u8,
    cap: usize,
    snonce: *const u8,
    mic: *const u8,
    rsn_ie: *const u8,
    rsn_ie_len: usize,
) -> i32 {
    if state.is_null() || buf.is_null() || snonce.is_null() || mic.is_null() {
        return NET80211_ERR_INVAL;
    }
    if rsn_ie_len > 0 && rsn_ie.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &*state };
    if st.state != NET80211_WPA_WAIT_MSG3 && st.state != NET80211_WPA_WAIT_MSG1 {
        /* allow building after rx msg1 moved state */
    }
    let mut key = Net80211EapolKeyFrame::default();
    key.version = 1;
    key.packet_type = NET80211_EAPOL_TYPE_KEY;
    key.descriptor_type = NET80211_EAPOL_DESC_RSN;
    key.key_info = NET80211_KEY_INFO_MIC | NET80211_KEY_INFO_PAIRWISE;
    key.key_length = 16;
    key.replay_counter = st.replay_counter;
    unsafe {
        core::ptr::copy_nonoverlapping(snonce, key.key_nonce.as_mut_ptr(), 32);
    }
    unsafe {
        core::ptr::copy_nonoverlapping(mic, key.key_mic.as_mut_ptr(), 16);
    }
    key.body_len = (NET80211_EAPOL_KEY_MIN_LEN + rsn_ie_len) as u16;
    key.key_data_len = rsn_ie_len as u16;
    net80211_eapol_build(
        buf,
        cap,
        &key as *const Net80211EapolKeyFrame,
        rsn_ie,
        rsn_ie_len,
    )
}

#[no_mangle]
pub extern "C" fn net80211_wpa_build_msg4(
    state: *const Net80211WpaState,
    buf: *mut u8,
    cap: usize,
    mic: *const u8,
) -> i32 {
    if state.is_null() || buf.is_null() || mic.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &*state };
    let mut key = Net80211EapolKeyFrame::default();
    key.version = 1;
    key.packet_type = NET80211_EAPOL_TYPE_KEY;
    key.descriptor_type = NET80211_EAPOL_DESC_RSN;
    key.key_info = NET80211_KEY_INFO_MIC
        | NET80211_KEY_INFO_PAIRWISE
        | NET80211_KEY_INFO_SECURE
        | NET80211_KEY_INFO_ACK;
    /* Msg4 is from supplicant: ACK bit not set in real 802.11 (AP sets ACK).
     * Keep it explicit: supplicant msg4 has MIC|SECURE|PAIRWISE. */
    key.key_info = NET80211_KEY_INFO_MIC | NET80211_KEY_INFO_SECURE | NET80211_KEY_INFO_PAIRWISE;
    key.key_length = 16;
    key.replay_counter = st.replay_counter;
    unsafe {
        core::ptr::copy_nonoverlapping(mic, key.key_mic.as_mut_ptr(), 16);
    }
    key.body_len = NET80211_EAPOL_KEY_MIN_LEN as u16;
    key.key_data_len = 0;
    net80211_eapol_build(
        buf,
        cap,
        &key as *const Net80211EapolKeyFrame,
        core::ptr::null(),
        0,
    )
}

#[no_mangle]
pub extern "C" fn net80211_wpa_rx_group_msg1(
    state: *mut Net80211WpaState,
    frame: *const u8,
    len: usize,
    verify_mic: Option<Net80211MicVerifyFn>,
    install_gtk: Option<Net80211KeyInstallFn>,
    ctx: *mut core::ffi::c_void,
    scratch: *mut u8,
    scratch_cap: usize,
) -> i32 {
    if state.is_null() || frame.is_null() || scratch.is_null() {
        return NET80211_ERR_INVAL;
    }
    let Some(verify_mic_fn) = verify_mic else {
        return NET80211_ERR_INVAL;
    };
    let Some(install_gtk_fn) = install_gtk else {
        return NET80211_ERR_INVAL;
    };
    let st = unsafe { &mut *state };
    if st.state != NET80211_WPA_COMPLETE {
        return NET80211_ERR_STATE;
    }
    let mut key = Net80211EapolKeyFrame::default();
    let mut kd_off = 0usize;
    let rc = net80211_eapol_parse(
        frame,
        len,
        &mut key as *mut Net80211EapolKeyFrame,
        &mut kd_off,
    );
    if rc != NET80211_OK {
        return rc;
    }
    if key.packet_type != NET80211_EAPOL_TYPE_KEY || key.descriptor_type != NET80211_EAPOL_DESC_RSN
    {
        return NET80211_ERR_INVAL;
    }
    /* Group key msg1: ACK|MIC|SECURE, not pairwise */
    let need = NET80211_KEY_INFO_ACK | NET80211_KEY_INFO_MIC | NET80211_KEY_INFO_SECURE;
    if (key.key_info & need) != need || (key.key_info & NET80211_KEY_INFO_PAIRWISE) != 0 {
        return NET80211_ERR_INVAL;
    }
    if !replay_counter_gt(&key.replay_counter, &st.replay_counter) {
        st.state = NET80211_WPA_FAILED;
        return NET80211_ERR_STATE;
    }
    if scratch_cap < len {
        return NET80211_ERR_TRUNC;
    }
    let tmp = unsafe { core::slice::from_raw_parts_mut(scratch, len) };
    let src = unsafe { core::slice::from_raw_parts(frame, len) };
    tmp.copy_from_slice(src);
    let mic_off = NET80211_EAPOL_HDR_LEN + 77;
    let mut i = 0usize;
    while i < 16 {
        tmp[mic_off + i] = 0;
        i += 1;
    }
    let mic_rc = unsafe { verify_mic_fn(ctx, tmp.as_ptr(), len, key.key_mic.as_ptr()) };
    if mic_rc != 0 {
        st.state = NET80211_WPA_FAILED;
        return NET80211_ERR_INVAL;
    }
    let key_data = unsafe { frame.add(kd_off) };
    let install_rc = unsafe { install_gtk_fn(ctx, key_data, key.key_data_len as usize) };
    if install_rc != 0 {
        st.state = NET80211_WPA_FAILED;
        return NET80211_ERR_INVAL;
    }
    st.replay_counter = key.replay_counter;
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_wpa_build_group_msg2(
    state: *const Net80211WpaState,
    buf: *mut u8,
    cap: usize,
    mic: *const u8,
) -> i32 {
    if state.is_null() || buf.is_null() || mic.is_null() {
        return NET80211_ERR_INVAL;
    }
    let st = unsafe { &*state };
    let mut key = Net80211EapolKeyFrame::default();
    key.version = 1;
    key.packet_type = NET80211_EAPOL_TYPE_KEY;
    key.descriptor_type = NET80211_EAPOL_DESC_RSN;
    key.key_info = NET80211_KEY_INFO_MIC | NET80211_KEY_INFO_SECURE;
    key.key_length = 0;
    key.replay_counter = st.replay_counter;
    unsafe {
        core::ptr::copy_nonoverlapping(mic, key.key_mic.as_mut_ptr(), 16);
    }
    key.body_len = NET80211_EAPOL_KEY_MIN_LEN as u16;
    key.key_data_len = 0;
    net80211_eapol_build(
        buf,
        cap,
        &key as *const Net80211EapolKeyFrame,
        core::ptr::null(),
        0,
    )
}
/* --- Stage 2: CCMP helpers (no crypto, layout only) --- */

pub const NET80211_CCMP_HDR_LEN: usize = 8;
pub const NET80211_CCMP_NONCE_LEN: usize = 13;
pub const NET80211_CCMP_PN_LEN: usize = 6;
pub const NET80211_CCMP_MIC_LEN: usize = 8;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Net80211CcmpHdr {
    pub pn: [u8; NET80211_CCMP_PN_LEN],
    pub key_id: u8,
}

#[no_mangle]
pub extern "C" fn net80211_ccmp_build_header(
    buf: *mut u8,
    cap: usize,
    hdr: *const Net80211CcmpHdr,
) -> i32 {
    if buf.is_null() || hdr.is_null() {
        return NET80211_ERR_INVAL;
    }
    if cap < NET80211_CCMP_HDR_LEN {
        return NET80211_ERR_TRUNC;
    }
    let h = unsafe { &*hdr };
    let out = unsafe { core::slice::from_raw_parts_mut(buf, cap) };
    out[0] = h.pn[0];
    out[1] = h.pn[1];
    out[2] = 0;
    out[3] = 0x20 | ((h.key_id & 0x03) << 6);
    out[4] = h.pn[2];
    out[5] = h.pn[3];
    out[6] = h.pn[4];
    out[7] = h.pn[5];
    NET80211_CCMP_HDR_LEN as i32
}

#[no_mangle]
pub extern "C" fn net80211_ccmp_parse_header(
    buf: *const u8,
    len: usize,
    out: *mut Net80211CcmpHdr,
) -> i32 {
    if buf.is_null() || out.is_null() {
        return NET80211_ERR_INVAL;
    }
    if len < NET80211_CCMP_HDR_LEN {
        return NET80211_ERR_TRUNC;
    }
    let b = unsafe { core::slice::from_raw_parts(buf, len) };
    if (b[3] & 0x20) == 0 {
        return NET80211_ERR_INVAL;
    }
    let mut pn = [0u8; NET80211_CCMP_PN_LEN];
    pn[0] = b[0];
    pn[1] = b[1];
    pn[2] = b[4];
    pn[3] = b[5];
    pn[4] = b[6];
    pn[5] = b[7];
    let key_id = (b[3] >> 6) & 0x03;
    unsafe {
        *out = Net80211CcmpHdr { pn, key_id };
    }
    NET80211_OK
}

#[no_mangle]
pub extern "C" fn net80211_ccmp_build_nonce(
    out: *mut u8,
    cap: usize,
    priority: u8,
    addr2: *const u8,
    pn: *const u8,
) -> i32 {
    if out.is_null() || addr2.is_null() || pn.is_null() {
        return NET80211_ERR_INVAL;
    }
    if cap < NET80211_CCMP_NONCE_LEN {
        return NET80211_ERR_TRUNC;
    }
    let dst = unsafe { core::slice::from_raw_parts_mut(out, cap) };
    let a2 = unsafe { core::slice::from_raw_parts(addr2, 6) };
    let p = unsafe { core::slice::from_raw_parts(pn, 6) };
    dst[0] = priority & 0x0f;
    dst[1..7].copy_from_slice(a2);
    /* PN is stored as PN0..PN5 in our struct; nonce uses PN5..PN0 */
    dst[7] = p[5];
    dst[8] = p[4];
    dst[9] = p[3];
    dst[10] = p[2];
    dst[11] = p[1];
    dst[12] = p[0];
    NET80211_CCMP_NONCE_LEN as i32
}

#[no_mangle]
pub extern "C" fn net80211_ccmp_build_aad(
    out: *mut u8,
    cap: usize,
    fc_masked: u16,
    a1: *const u8,
    a2: *const u8,
    a3: *const u8,
    sc_masked: u16,
) -> i32 {
    if out.is_null() || a1.is_null() || a2.is_null() || a3.is_null() {
        return NET80211_ERR_INVAL;
    }
    if cap < 22 {
        return NET80211_ERR_TRUNC;
    }
    let dst = unsafe { core::slice::from_raw_parts_mut(out, cap) };
    let a1b = unsafe { core::slice::from_raw_parts(a1, 6) };
    let a2b = unsafe { core::slice::from_raw_parts(a2, 6) };
    let a3b = unsafe { core::slice::from_raw_parts(a3, 6) };
    let fc = fc_masked.to_le_bytes();
    dst[0] = fc[0];
    dst[1] = fc[1];
    dst[2..8].copy_from_slice(a1b);
    dst[8..14].copy_from_slice(a2b);
    dst[14..20].copy_from_slice(a3b);
    let sc = sc_masked.to_le_bytes();
    dst[20] = sc[0];
    dst[21] = sc[1];
    22
}

pub type Net80211CcmCryptFn = unsafe extern "C" fn(
    ctx: *mut core::ffi::c_void,
    key: *const u8,
    key_len: usize,
    nonce: *const u8,
    aad: *const u8,
    aad_len: usize,
    input: *const u8,
    input_len: usize,
    output: *mut u8,
    output_cap: usize,
    out_len: *mut usize,
    encrypt: i32,
) -> i32;

#[no_mangle]
pub extern "C" fn net80211_ccmp_crypt(
    crypt: Option<Net80211CcmCryptFn>,
    ctx: *mut core::ffi::c_void,
    key: *const u8,
    key_len: usize,
    nonce: *const u8,
    aad: *const u8,
    aad_len: usize,
    input: *const u8,
    input_len: usize,
    output: *mut u8,
    output_cap: usize,
    out_len: *mut usize,
    encrypt: i32,
) -> i32 {
    let Some(cb) = crypt else {
        return NET80211_ERR_INVAL;
    };
    if key.is_null() || nonce.is_null() || out_len.is_null() {
        return NET80211_ERR_INVAL;
    }
    if aad_len > 0 && aad.is_null() {
        return NET80211_ERR_INVAL;
    }
    if input_len > 0 && input.is_null() {
        return NET80211_ERR_INVAL;
    }
    if output_cap > 0 && output.is_null() {
        return NET80211_ERR_INVAL;
    }
    /* SAFETY: FFI boundary; caller provides valid callback and buffers. */
    unsafe {
        cb(
            ctx, key, key_len, nonce, aad, aad_len, input, input_len, output, output_cap, out_len,
            encrypt,
        )
    }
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

    #[test]
    fn sta_scan_flow_and_overflow() {
        let mut sta = Net80211Sta::default();
        assert_eq!(net80211_sta_init(&mut sta as *mut Net80211Sta), NET80211_OK);
        assert_eq!(
            net80211_sta_state(&sta as *const Net80211Sta),
            NET80211_STA_IDLE
        );
        assert_eq!(
            net80211_sta_scan_start(&mut sta as *mut Net80211Sta, 1000),
            NET80211_OK
        );
        assert_eq!(
            net80211_sta_state(&sta as *const Net80211Sta),
            NET80211_STA_SCANNING
        );

        let mut bssid3 = [0x66u8, 0x77, 0x88, 0x99, 0xaa, 0xbb];
        for i in 0..5u8 {
            bssid3[5] = i;
            let mut frame = make_beacon(b"net", i + 1, i % 2 == 0);
            // patch bssid (addr3)
            frame[16..22].copy_from_slice(&bssid3);
            let rc =
                net80211_sta_scan_feed(&mut sta as *mut Net80211Sta, frame.as_ptr(), frame.len());
            assert_eq!(rc, NET80211_OK);
            assert_eq!(
                net80211_sta_state(&sta as *const Net80211Sta),
                NET80211_STA_FOUND
            );
        }
        // overflow: max 4 results kept
        assert_eq!(net80211_sta_scan_count(&sta as *const Net80211Sta), 4);

        let mut out = Net80211ScanResult::default();
        assert_eq!(
            net80211_sta_scan_result(
                &sta as *const Net80211Sta,
                0,
                &mut out as *mut Net80211ScanResult
            ),
            NET80211_OK
        );
        assert_eq!(out.channel, 1);
        assert_eq!(out.has_rsn, 1);
        assert_eq!(
            net80211_sta_select(&mut sta as *mut Net80211Sta, 0),
            NET80211_OK
        );
        assert_eq!(sta.selected, 0);
    }

    #[test]
    fn sta_auth_assoc_transitions() {
        let mut sta = Net80211Sta::default();
        net80211_sta_init(&mut sta as *mut Net80211Sta);
        net80211_sta_scan_start(&mut sta as *mut Net80211Sta, 500);
        let frame = make_beacon(b"atto", 6, true);
        assert_eq!(
            net80211_sta_scan_feed(&mut sta as *mut Net80211Sta, frame.as_ptr(), frame.len()),
            NET80211_OK
        );
        assert_eq!(
            net80211_sta_select(&mut sta as *mut Net80211Sta, 0),
            NET80211_OK
        );

        assert_eq!(
            net80211_sta_begin_auth(&mut sta as *mut Net80211Sta, 200),
            NET80211_OK
        );
        assert_eq!(
            net80211_sta_state(&sta as *const Net80211Sta),
            NET80211_STA_AUTHENTICATING
        );

        // bad auth response (status != 0)
        let mut auth_bad = [0u8; NET80211_HDR_LEN + 6];
        let hdr = Net80211Hdr {
            frame_control: NET80211_FC_SUBTYPE_AUTH,
            duration: 0,
            addr1: [0; 6],
            addr2: [0; 6],
            addr3: [0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb],
            seq_ctrl: 0,
        };
        net80211_build_header(
            auth_bad.as_mut_ptr(),
            auth_bad.len(),
            &hdr as *const Net80211Hdr,
        );
        // alg=0 seq=2 status=1
        auth_bad[NET80211_HDR_LEN + 2] = 2;
        auth_bad[NET80211_HDR_LEN + 4] = 1;
        assert_eq!(
            net80211_sta_feed_auth(
                &mut sta as *mut Net80211Sta,
                auth_bad.as_ptr(),
                auth_bad.len()
            ),
            NET80211_OK
        );
        assert_eq!(
            net80211_sta_state(&sta as *const Net80211Sta),
            NET80211_STA_FAILED
        );
        assert_eq!(
            net80211_sta_reason(&sta as *const Net80211Sta),
            NET80211_REASON_AUTH_REJECT
        );

        // restart and succeed
        net80211_sta_scan_start(&mut sta as *mut Net80211Sta, 500);
        net80211_sta_scan_feed(&mut sta as *mut Net80211Sta, frame.as_ptr(), frame.len());
        net80211_sta_select(&mut sta as *mut Net80211Sta, 0);
        net80211_sta_begin_auth(&mut sta as *mut Net80211Sta, 200);
        let mut auth_ok = auth_bad.clone();
        auth_ok[NET80211_HDR_LEN + 4] = 0;
        assert_eq!(
            net80211_sta_feed_auth(
                &mut sta as *mut Net80211Sta,
                auth_ok.as_ptr(),
                auth_ok.len()
            ),
            NET80211_OK
        );
        assert_eq!(
            net80211_sta_state(&sta as *const Net80211Sta),
            NET80211_STA_AUTHENTICATED
        );

        assert_eq!(
            net80211_sta_begin_assoc(&mut sta as *mut Net80211Sta, 200, 10),
            NET80211_OK
        );
        assert_eq!(
            net80211_sta_state(&sta as *const Net80211Sta),
            NET80211_STA_ASSOCIATING
        );

        let mut assoc_ok = [0u8; NET80211_HDR_LEN + 6];
        let hdr2 = Net80211Hdr {
            frame_control: NET80211_FC_SUBTYPE_ASSOC_RESP,
            duration: 0,
            addr1: [0; 6],
            addr2: [0; 6],
            addr3: [0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb],
            seq_ctrl: 0,
        };
        net80211_build_header(
            assoc_ok.as_mut_ptr(),
            assoc_ok.len(),
            &hdr2 as *const Net80211Hdr,
        );
        // cap=1 status=0 aid=1
        assoc_ok[NET80211_HDR_LEN] = 1;
        assoc_ok[NET80211_HDR_LEN + 4] = 1;
        assert_eq!(
            net80211_sta_feed_assoc(
                &mut sta as *mut Net80211Sta,
                assoc_ok.as_ptr(),
                assoc_ok.len()
            ),
            NET80211_OK
        );
        assert_eq!(
            net80211_sta_state(&sta as *const Net80211Sta),
            NET80211_STA_ASSOCIATED
        );
    }

    #[test]
    fn sta_timeout() {
        let mut sta = Net80211Sta::default();
        net80211_sta_init(&mut sta as *mut Net80211Sta);
        net80211_sta_scan_start(&mut sta as *mut Net80211Sta, 100);
        assert_eq!(
            net80211_sta_tick(&mut sta as *mut Net80211Sta, 50),
            NET80211_OK
        );
        assert_eq!(
            net80211_sta_state(&sta as *const Net80211Sta),
            NET80211_STA_SCANNING
        );
        assert_eq!(
            net80211_sta_tick(&mut sta as *mut Net80211Sta, 50),
            NET80211_OK
        );
        assert_eq!(
            net80211_sta_state(&sta as *const Net80211Sta),
            NET80211_STA_FAILED
        );
        assert_eq!(
            net80211_sta_reason(&sta as *const Net80211Sta),
            NET80211_REASON_TIMEOUT
        );
    }

    fn make_eapol_key(
        key_info: u16,
        replay: [u8; 8],
        nonce: [u8; 32],
        mic: [u8; 16],
        key_data: &[u8],
    ) -> Vec<u8> {
        let mut frame =
            vec![0u8; NET80211_EAPOL_HDR_LEN + NET80211_EAPOL_KEY_MIN_LEN + key_data.len()];
        let k = Net80211EapolKeyFrame {
            version: 1,
            packet_type: NET80211_EAPOL_TYPE_KEY,
            body_len: (NET80211_EAPOL_KEY_MIN_LEN + key_data.len()) as u16,
            descriptor_type: NET80211_EAPOL_DESC_RSN,
            key_info,
            key_length: 16,
            replay_counter: replay,
            key_nonce: nonce,
            key_iv: [0; 16],
            key_rsc: [0; 8],
            key_id: [0; 8],
            key_mic: mic,
            key_data_len: key_data.len() as u16,
        };
        let rc = net80211_eapol_build(
            frame.as_mut_ptr(),
            frame.len(),
            &k as *const Net80211EapolKeyFrame,
            key_data.as_ptr(),
            key_data.len(),
        );
        assert!(rc > 0);
        frame
    }

    #[test]
    fn eapol_parse_build_roundtrip() {
        let nonce = [7u8; 32];
        let frame = make_eapol_key(
            NET80211_KEY_INFO_ACK | NET80211_KEY_INFO_PAIRWISE,
            [0, 0, 0, 0, 0, 0, 0, 1],
            nonce,
            [0; 16],
            &[1, 2, 3],
        );
        let mut out = Net80211EapolKeyFrame::default();
        let mut kd_off = 0usize;
        let rc = net80211_eapol_parse(
            frame.as_ptr(),
            frame.len(),
            &mut out as *mut Net80211EapolKeyFrame,
            &mut kd_off as *mut usize,
        );
        assert_eq!(rc, NET80211_OK);
        assert_eq!(out.version, 1);
        assert_eq!(out.packet_type, NET80211_EAPOL_TYPE_KEY);
        assert_eq!(out.replay_counter[7], 1);
        assert_eq!(out.key_nonce, nonce);
        assert_eq!(out.key_data_len, 3);
        assert_eq!(&frame[kd_off..kd_off + 3], &[1, 2, 3]);
    }

    unsafe extern "C" fn verify_ok(
        _ctx: *mut core::ffi::c_void,
        _frame: *const u8,
        _len: usize,
        _mic: *const u8,
    ) -> i32 {
        0
    }
    unsafe extern "C" fn verify_bad(
        _ctx: *mut core::ffi::c_void,
        _frame: *const u8,
        _len: usize,
        _mic: *const u8,
    ) -> i32 {
        -1
    }
    unsafe extern "C" fn install_ok(
        _ctx: *mut core::ffi::c_void,
        key_data: *const u8,
        key_data_len: usize,
    ) -> i32 {
        if key_data.is_null() && key_data_len > 0 {
            return -1;
        }
        0
    }

    #[test]
    fn wpa4way_success_and_replay_reject() {
        let mut st = Net80211WpaState::default();
        assert_eq!(
            net80211_wpa_init(&mut st as *mut Net80211WpaState),
            NET80211_OK
        );
        assert_eq!(
            net80211_wpa_start(&mut st as *mut Net80211WpaState),
            NET80211_OK
        );
        assert_eq!(
            net80211_wpa_state(&st as *const Net80211WpaState),
            NET80211_WPA_WAIT_MSG1
        );

        let anonce = [9u8; 32];
        let msg1 = make_eapol_key(
            NET80211_KEY_INFO_ACK | NET80211_KEY_INFO_PAIRWISE,
            [0, 0, 0, 0, 0, 0, 0, 1],
            anonce,
            [0; 16],
            &[],
        );
        let mut anonce_out = [0u8; 32];
        assert_eq!(
            net80211_wpa_rx_msg1(
                &mut st as *mut Net80211WpaState,
                msg1.as_ptr(),
                msg1.len(),
                anonce_out.as_mut_ptr()
            ),
            NET80211_OK
        );
        assert_eq!(anonce_out, anonce);
        assert_eq!(
            net80211_wpa_state(&st as *const Net80211WpaState),
            NET80211_WPA_WAIT_MSG3
        );

        let snonce = [8u8; 32];
        assert_eq!(
            net80211_wpa_set_snonce(&mut st as *mut Net80211WpaState, snonce.as_ptr()),
            NET80211_OK
        );

        let msg3 = make_eapol_key(
            NET80211_KEY_INFO_ACK
                | NET80211_KEY_INFO_MIC
                | NET80211_KEY_INFO_PAIRWISE
                | NET80211_KEY_INFO_INSTALL,
            [0, 0, 0, 0, 0, 0, 0, 2],
            anonce,
            [1u8; 16],
            &[0xaa, 0xbb],
        );
        let mut scratch = vec![0u8; msg3.len()];
        assert_eq!(
            net80211_wpa_rx_msg3(
                &mut st as *mut Net80211WpaState,
                msg3.as_ptr(),
                msg3.len(),
                Some(verify_ok),
                Some(install_ok),
                core::ptr::null_mut(),
                scratch.as_mut_ptr(),
                scratch.len()
            ),
            NET80211_OK
        );
        assert_eq!(
            net80211_wpa_state(&st as *const Net80211WpaState),
            NET80211_WPA_COMPLETE
        );

        // replayed msg3 (same counter) must be rejected
        let mut st2 = Net80211WpaState::default();
        net80211_wpa_start(&mut st2 as *mut Net80211WpaState);
        net80211_wpa_rx_msg1(
            &mut st2 as *mut Net80211WpaState,
            msg1.as_ptr(),
            msg1.len(),
            anonce_out.as_mut_ptr(),
        );
        // first msg3 ok
        assert_eq!(
            net80211_wpa_rx_msg3(
                &mut st2 as *mut Net80211WpaState,
                msg3.as_ptr(),
                msg3.len(),
                Some(verify_ok),
                Some(install_ok),
                core::ptr::null_mut(),
                scratch.as_mut_ptr(),
                scratch.len()
            ),
            NET80211_OK
        );
        // replay: state is COMPLETE so not accepted
        let rc = net80211_wpa_rx_msg3(
            &mut st2 as *mut Net80211WpaState,
            msg3.as_ptr(),
            msg3.len(),
            Some(verify_ok),
            Some(install_ok),
            core::ptr::null_mut(),
            scratch.as_mut_ptr(),
            scratch.len(),
        );
        assert_eq!(rc, NET80211_ERR_STATE);
    }

    #[test]
    fn wpa_replay_counter_reject() {
        let mut st = Net80211WpaState::default();
        net80211_wpa_start(&mut st as *mut Net80211WpaState);
        let anonce = [9u8; 32];
        let msg1 = make_eapol_key(
            NET80211_KEY_INFO_ACK | NET80211_KEY_INFO_PAIRWISE,
            [0, 0, 0, 0, 0, 0, 0, 5],
            anonce,
            [0; 16],
            &[],
        );
        let mut anonce_out = [0u8; 32];
        net80211_wpa_rx_msg1(
            &mut st as *mut Net80211WpaState,
            msg1.as_ptr(),
            msg1.len(),
            anonce_out.as_mut_ptr(),
        );

        let msg3_replay = make_eapol_key(
            NET80211_KEY_INFO_ACK
                | NET80211_KEY_INFO_MIC
                | NET80211_KEY_INFO_PAIRWISE
                | NET80211_KEY_INFO_INSTALL,
            [0, 0, 0, 0, 0, 0, 0, 5],
            anonce,
            [1u8; 16],
            &[0xaa],
        );
        let mut scratch = vec![0u8; msg3_replay.len()];
        let rc = net80211_wpa_rx_msg3(
            &mut st as *mut Net80211WpaState,
            msg3_replay.as_ptr(),
            msg3_replay.len(),
            Some(verify_ok),
            Some(install_ok),
            core::ptr::null_mut(),
            scratch.as_mut_ptr(),
            scratch.len(),
        );
        assert_eq!(rc, NET80211_ERR_STATE);
        assert_eq!(
            net80211_wpa_state(&st as *const Net80211WpaState),
            NET80211_WPA_FAILED
        );
    }

    #[test]
    fn wpa_bad_mic_reject() {
        let mut st = Net80211WpaState::default();
        net80211_wpa_start(&mut st as *mut Net80211WpaState);
        let anonce = [1u8; 32];
        let msg1 = make_eapol_key(
            NET80211_KEY_INFO_ACK | NET80211_KEY_INFO_PAIRWISE,
            [0, 0, 0, 0, 0, 0, 0, 1],
            anonce,
            [0; 16],
            &[],
        );
        let mut anonce_out = [0u8; 32];
        net80211_wpa_rx_msg1(
            &mut st as *mut Net80211WpaState,
            msg1.as_ptr(),
            msg1.len(),
            anonce_out.as_mut_ptr(),
        );
        let msg3 = make_eapol_key(
            NET80211_KEY_INFO_ACK
                | NET80211_KEY_INFO_MIC
                | NET80211_KEY_INFO_PAIRWISE
                | NET80211_KEY_INFO_INSTALL,
            [0, 0, 0, 0, 0, 0, 0, 2],
            anonce,
            [1u8; 16],
            &[0xaa],
        );
        let mut scratch = vec![0u8; msg3.len()];
        let rc = net80211_wpa_rx_msg3(
            &mut st as *mut Net80211WpaState,
            msg3.as_ptr(),
            msg3.len(),
            Some(verify_bad),
            Some(install_ok),
            core::ptr::null_mut(),
            scratch.as_mut_ptr(),
            scratch.len(),
        );
        assert_eq!(rc, NET80211_ERR_INVAL);
        assert_eq!(
            net80211_wpa_state(&st as *const Net80211WpaState),
            NET80211_WPA_FAILED
        );
    }

    #[test]
    fn ccmp_header_roundtrip_and_nonce() {
        let hdr = Net80211CcmpHdr {
            pn: [1, 2, 3, 4, 5, 6],
            key_id: 1,
        };
        let mut buf = [0u8; NET80211_CCMP_HDR_LEN];
        let rc =
            net80211_ccmp_build_header(buf.as_mut_ptr(), buf.len(), &hdr as *const Net80211CcmpHdr);
        assert_eq!(rc, NET80211_CCMP_HDR_LEN as i32);
        // known layout: PN0,PN1,rsvd,extIV|keyid,PN2,PN3,PN4,PN5
        assert_eq!(buf, [1, 2, 0, 0x20 | (1 << 6), 3, 4, 5, 6]);

        let mut out = Net80211CcmpHdr::default();
        let rc =
            net80211_ccmp_parse_header(buf.as_ptr(), buf.len(), &mut out as *mut Net80211CcmpHdr);
        assert_eq!(rc, NET80211_OK);
        assert_eq!(out, hdr);

        let addr2 = [0x10u8, 0x22, 0x33, 0x44, 0x55, 0x66];
        let mut nonce = [0u8; NET80211_CCMP_NONCE_LEN];
        let rc = net80211_ccmp_build_nonce(
            nonce.as_mut_ptr(),
            nonce.len(),
            0,
            addr2.as_ptr(),
            hdr.pn.as_ptr(),
        );
        assert_eq!(rc, NET80211_CCMP_NONCE_LEN as i32);
        // priority | A2 | PN5..PN0
        assert_eq!(nonce[0], 0);
        assert_eq!(&nonce[1..7], &addr2);
        assert_eq!(&nonce[7..13], &[6, 5, 4, 3, 2, 1]);
    }

    #[test]
    fn ccmp_build_aad_layout() {
        let a1 = [1u8, 2, 3, 4, 5, 6];
        let a2 = [7u8, 8, 9, 10, 11, 12];
        let a3 = [13u8, 14, 15, 16, 17, 18];
        let mut aad = [0u8; 22];
        let rc = net80211_ccmp_build_aad(
            aad.as_mut_ptr(),
            aad.len(),
            0x8841,
            a1.as_ptr(),
            a2.as_ptr(),
            a3.as_ptr(),
            0x0002,
        );
        assert_eq!(rc, 22);
        assert_eq!(&aad[0..2], &0x8841u16.to_le_bytes());
        assert_eq!(&aad[2..8], &a1);
        assert_eq!(&aad[8..14], &a2);
        assert_eq!(&aad[14..20], &a3);
        assert_eq!(&aad[20..22], &0x0002u16.to_le_bytes());
    }

    #[test]
    fn ccmp_header_rejects_bad_extiv() {
        let mut buf = [1u8, 2, 0, 0x00, 3, 4, 5, 6]; // ext IV bit missing
        let mut out = Net80211CcmpHdr::default();
        let rc =
            net80211_ccmp_parse_header(buf.as_ptr(), buf.len(), &mut out as *mut Net80211CcmpHdr);
        assert_eq!(rc, NET80211_ERR_INVAL);
        buf[3] = 0x20;
        assert_eq!(
            net80211_ccmp_parse_header(buf.as_ptr(), buf.len(), &mut out as *mut Net80211CcmpHdr),
            NET80211_OK
        );
    }

    #[test]
    fn sta_scan_feed_rssi_and_retry() {
        let mut sta = Net80211Sta::default();
        assert_eq!(net80211_sta_init(&mut sta as *mut _), NET80211_OK);
        assert_eq!(
            net80211_sta_set_retry_limit(&mut sta as *mut _, 2),
            NET80211_OK
        );
        assert_eq!(
            net80211_sta_scan_start(&mut sta as *mut _, 100),
            NET80211_OK
        );
        let frame = make_beacon(b"atto", 1, true);
        assert_eq!(
            net80211_sta_scan_feed_rssi(&mut sta as *mut _, frame.as_ptr(), frame.len(), -42),
            NET80211_OK
        );
        assert_eq!(net80211_sta_scan_count(&sta as *const _), 1);
        let mut r = Net80211ScanResult::default();
        assert_eq!(
            net80211_sta_scan_result(&sta as *const _, 0, &mut r as *mut _),
            NET80211_OK
        );
        assert_eq!(r.rssi, -42);
        assert_eq!(r.has_rsn, 1);

        /* retry on timeout */
        let mut sta2 = Net80211Sta::default();
        net80211_sta_init(&mut sta2 as *mut _);
        net80211_sta_set_retry_limit(&mut sta2 as *mut _, 1);
        net80211_sta_scan_start(&mut sta2 as *mut _, 10);
        assert_eq!(net80211_sta_tick(&mut sta2 as *mut _, 10), NET80211_OK);
        assert_eq!(net80211_sta_state(&sta2 as *const _), NET80211_STA_SCANNING);
        assert_eq!(
            net80211_sta_event(&sta2 as *const _),
            NET80211_STA_EVENT_RETRY
        );
        assert_eq!(net80211_sta_tick(&mut sta2 as *mut _, 10), NET80211_OK);
        assert_eq!(net80211_sta_state(&sta2 as *const _), NET80211_STA_FAILED);
        assert_eq!(
            net80211_sta_reason(&sta2 as *const _),
            NET80211_REASON_TIMEOUT
        );
    }

    #[test]
    fn sta_deauth_disassoc() {
        let mut sta = Net80211Sta::default();
        net80211_sta_init(&mut sta as *mut _);
        let frame = make_beacon(b"net", 6, false);
        net80211_sta_scan_start(&mut sta as *mut _, 0);
        net80211_sta_scan_feed(&mut sta as *mut _, frame.as_ptr(), frame.len());
        net80211_sta_select(&mut sta as *mut _, 0);
        net80211_sta_begin_auth(&mut sta as *mut _, 0);
        /* fake auth ok by moving state directly via feed */
        let bssid = [0x66u8, 0x77, 0x88, 0x99, 0xaa, 0xbb];
        let local = [0x02u8, 0, 0, 0, 0, 1];
        let mut auth = [0u8; 30];
        let hdr = Net80211Hdr {
            frame_control: NET80211_FC_SUBTYPE_AUTH,
            duration: 0,
            addr1: local,
            addr2: bssid,
            addr3: bssid,
            seq_ctrl: 0,
        };
        net80211_build_header(auth.as_mut_ptr(), auth.len(), &hdr as *const _);
        auth[24] = 0;
        auth[25] = 0;
        auth[26] = 2;
        auth[27] = 0;
        auth[28] = 0;
        auth[29] = 0;
        assert_eq!(
            net80211_sta_feed_auth(&mut sta as *mut _, auth.as_ptr(), auth.len()),
            NET80211_OK
        );
        assert_eq!(
            net80211_sta_state(&sta as *const _),
            NET80211_STA_AUTHENTICATED
        );

        /* deauth */
        let mut da = [0u8; 26];
        let dh = Net80211Hdr {
            frame_control: NET80211_FC_SUBTYPE_DEAUTH,
            duration: 0,
            addr1: local,
            addr2: bssid,
            addr3: bssid,
            seq_ctrl: 0,
        };
        net80211_build_header(da.as_mut_ptr(), da.len(), &dh as *const _);
        da[24] = 7;
        da[25] = 0;
        assert_eq!(
            net80211_sta_feed_deauth(&mut sta as *mut _, da.as_ptr(), da.len()),
            NET80211_OK
        );
        assert_eq!(net80211_sta_state(&sta as *const _), NET80211_STA_FAILED);
        assert_eq!(
            net80211_sta_reason(&sta as *const _),
            NET80211_REASON_DEAUTH
        );
    }

    #[test]
    fn rsn_ie_validation() {
        /* WPA2-PSK CCMP: ver=1, group=CCMP, pairwise=CCMP, akm=PSK */
        let rsn: [u8; 20] = [
            0x01, 0x00, /* ver */
            0x00, 0x0f, 0xac, 0x04, /* group CCMP */
            0x01, 0x00, /* pairwise count */
            0x00, 0x0f, 0xac, 0x04, /* pairwise CCMP */
            0x01, 0x00, /* akm count */
            0x00, 0x0f, 0xac, 0x02, /* akm PSK */
            0x00, 0x00, /* caps */
        ];
        assert_eq!(
            net80211_validate_rsn_ie(rsn.as_ptr(), rsn.len()),
            NET80211_OK
        );
        /* bad version */
        let mut bad = rsn;
        bad[0] = 2;
        assert_eq!(
            net80211_validate_rsn_ie(bad.as_ptr(), bad.len()),
            NET80211_ERR_INVAL
        );
        /* no CCMP */
        let mut bad2 = rsn;
        bad2[11] = 2; /* TKIP */
        assert_eq!(
            net80211_validate_rsn_ie(bad2.as_ptr(), bad2.len()),
            NET80211_ERR_INVAL
        );
        /* no PSK */
        let mut bad3 = rsn;
        bad3[17] = 1; /* 802.1X instead of PSK */
        assert_eq!(
            net80211_validate_rsn_ie(bad3.as_ptr(), bad3.len()),
            NET80211_ERR_INVAL
        );
    }

    #[test]
    fn wpa_build_msg2_msg4_and_group() {
        let mut st = Net80211WpaState::default();
        assert_eq!(net80211_wpa_init(&mut st as *mut _), NET80211_OK);
        assert_eq!(net80211_wpa_start(&mut st as *mut _), NET80211_OK);
        /* synthesize msg1 */
        let mut msg1 = vec![0u8; 4 + 95];
        msg1[0] = 1;
        msg1[1] = 3; // ver/type
        let body_len: u16 = 95;
        msg1[2] = (body_len >> 8) as u8;
        msg1[3] = (body_len & 0xff) as u8;
        let off = 4;
        msg1[off] = 2; // desc RSN
        let ki: u16 = NET80211_KEY_INFO_ACK | NET80211_KEY_INFO_PAIRWISE;
        msg1[off + 1] = (ki >> 8) as u8;
        msg1[off + 2] = (ki & 0xff) as u8;
        msg1[off + 3] = 0;
        msg1[off + 4] = 16; // key len
        for i in 0..8 {
            msg1[off + 5 + i] = i as u8;
        } // replay
        for i in 0..32 {
            msg1[off + 13 + i] = 0xAA;
        } // anonce
        let mut anonce_out = [0u8; 32];
        assert_eq!(
            net80211_wpa_rx_msg1(
                &mut st as *mut _,
                msg1.as_ptr(),
                msg1.len(),
                anonce_out.as_mut_ptr()
            ),
            NET80211_OK
        );
        assert_eq!(anonce_out[0], 0xAA);

        let snonce = [0xBBu8; 32];
        assert_eq!(
            net80211_wpa_set_snonce(&mut st as *mut _, snonce.as_ptr()),
            NET80211_OK
        );

        let mic = [0x11u8; 16];
        let rsn_ie: [u8; 20] = [
            1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 2, 0, 0,
        ];
        let mut msg2 = [0u8; 256];
        let n = net80211_wpa_build_msg2(
            &st as *const _,
            msg2.as_mut_ptr(),
            msg2.len(),
            snonce.as_ptr(),
            mic.as_ptr(),
            rsn_ie.as_ptr(),
            rsn_ie.len(),
        );
        assert!(n > 0);
        let mut parsed = Net80211EapolKeyFrame::default();
        let mut kd_off = 0usize;
        assert_eq!(
            net80211_eapol_parse(
                msg2.as_ptr(),
                n as usize,
                &mut parsed as *mut _,
                &mut kd_off
            ),
            NET80211_OK
        );
        assert_eq!(parsed.key_data_len as usize, rsn_ie.len());
        assert_eq!(parsed.key_nonce, snonce);
        assert_eq!(parsed.key_mic, mic);
        assert_eq!(
            parsed.key_info & NET80211_KEY_INFO_MIC,
            NET80211_KEY_INFO_MIC
        );

        let mut msg4 = [0u8; 128];
        let n4 =
            net80211_wpa_build_msg4(&st as *const _, msg4.as_mut_ptr(), msg4.len(), mic.as_ptr());
        assert!(n4 > 0);
        let mut p4 = Net80211EapolKeyFrame::default();
        let mut kd4 = 0usize;
        assert_eq!(
            net80211_eapol_parse(msg4.as_ptr(), n4 as usize, &mut p4 as *mut _, &mut kd4),
            NET80211_OK
        );
        assert_eq!(
            p4.key_info & NET80211_KEY_INFO_SECURE,
            NET80211_KEY_INFO_SECURE
        );
        assert_eq!(p4.key_info & NET80211_KEY_INFO_MIC, NET80211_KEY_INFO_MIC);
    }
}
