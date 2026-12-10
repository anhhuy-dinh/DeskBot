// Generated from the Muse gadget SDK's esp32/tests/vectors/link_pairing_v5.json
// (Apache-2.0, commit be0773a). Public synthetic test data only: locally administered example MAC; P-256 private scalars 1 (mobile), 2 (device), and 3 (test manufacturer signing key); counter-pattern nonces. No device or account data. Never provision these keys into hardware or firmware images.
#pragma once

struct MusePairingVector {
    const char* name; bool community; int epoch; const char* policy;
    const char* device_id; const char* node_id; const char* mac; const char* firmware_version;
    const char* mobile_pub; const char* device_pub; const char* mobile_nonce; const char* device_nonce;
    const char* transcript;
};

static const MusePairingVector kMusePairingVectors[] = {
    {"community_v5", true, 0, "confirm_press",
     "hatch-link:02:00:00:00:00:01", "homelink-000001", "02:00:00:00:00:01", "1.0.0",
     "BGsX0fLhLEJH-Lzm5WOkQPJ3A32BLeszoPShOUXYmMKWT-NC4v4af5uO5-tKfA-eFivOM1drMV7Oy7ZAaDe_UfU",
     "BHzyexiNA09-ilI4AwS1GsPAiWnid_IbNaYLSPxHZpl4B3dVENuO0EApPZrGn3Qw27p9reY86YIpngS3nSJ4c9E",
     "AAECAwQFBgcICQoLDA0ODw", "EBESExQVFhcYGRobHB0eHw",
     "hatch-link-pairing-v5\nversion=5\ninitiator_role=mobile\nresponder_role=link\ndevice_id=hatch-link:02:00:00:00:00:01\nnode_id=homelink-000001\nmac=02:00:00:00:00:01\nmodel=hatch_link\nfirmware_version=1.0.0\nselected_cipher_suite=p256-hkdf-sha256-aes-gcm-v1\npairing_auth=none\npairing_auth_epoch=0\npairing_policy=confirm_press\nconfirm_timeout_seconds=60\nmobile_pub=BGsX0fLhLEJH-Lzm5WOkQPJ3A32BLeszoPShOUXYmMKWT-NC4v4af5uO5-tKfA-eFivOM1drMV7Oy7ZAaDe_UfU\ndevice_pub=BHzyexiNA09-ilI4AwS1GsPAiWnid_IbNaYLSPxHZpl4B3dVENuO0EApPZrGn3Qw27p9reY86YIpngS3nSJ4c9E\nmobile_nonce=AAECAwQFBgcICQoLDA0ODw\ndevice_nonce=EBESExQVFhcYGRobHB0eHw"},
    {"official_v5", false, 1, "confirm_press",
     "hatch-link:02:00:00:00:00:01", "homelink-000001", "02:00:00:00:00:01", "1.0.0",
     "BGsX0fLhLEJH-Lzm5WOkQPJ3A32BLeszoPShOUXYmMKWT-NC4v4af5uO5-tKfA-eFivOM1drMV7Oy7ZAaDe_UfU",
     "BHzyexiNA09-ilI4AwS1GsPAiWnid_IbNaYLSPxHZpl4B3dVENuO0EApPZrGn3Qw27p9reY86YIpngS3nSJ4c9E",
     "AAECAwQFBgcICQoLDA0ODw", "EBESExQVFhcYGRobHB0eHw",
     "hatch-link-pairing-v5\nversion=5\ninitiator_role=mobile\nresponder_role=link\ndevice_id=hatch-link:02:00:00:00:00:01\nnode_id=homelink-000001\nmac=02:00:00:00:00:01\nmodel=hatch_link\nfirmware_version=1.0.0\nselected_cipher_suite=p256-hkdf-sha256-aes-gcm-v1\npairing_auth=fleet_ecdsa_p256_v1\npairing_auth_epoch=1\npairing_policy=confirm_press\nconfirm_timeout_seconds=60\nmobile_pub=BGsX0fLhLEJH-Lzm5WOkQPJ3A32BLeszoPShOUXYmMKWT-NC4v4af5uO5-tKfA-eFivOM1drMV7Oy7ZAaDe_UfU\ndevice_pub=BHzyexiNA09-ilI4AwS1GsPAiWnid_IbNaYLSPxHZpl4B3dVENuO0EApPZrGn3Qw27p9reY86YIpngS3nSJ4c9E\nmobile_nonce=AAECAwQFBgcICQoLDA0ODw\ndevice_nonce=EBESExQVFhcYGRobHB0eHw"},
    {"community_app_v5", true, 0, "confirm_app",
     "hatch-link:02:00:00:00:00:01", "homelink-000001", "02:00:00:00:00:01", "1.0.0",
     "BGsX0fLhLEJH-Lzm5WOkQPJ3A32BLeszoPShOUXYmMKWT-NC4v4af5uO5-tKfA-eFivOM1drMV7Oy7ZAaDe_UfU",
     "BHzyexiNA09-ilI4AwS1GsPAiWnid_IbNaYLSPxHZpl4B3dVENuO0EApPZrGn3Qw27p9reY86YIpngS3nSJ4c9E",
     "AAECAwQFBgcICQoLDA0ODw", "EBESExQVFhcYGRobHB0eHw",
     "hatch-link-pairing-v5\nversion=5\ninitiator_role=mobile\nresponder_role=link\ndevice_id=hatch-link:02:00:00:00:00:01\nnode_id=homelink-000001\nmac=02:00:00:00:00:01\nmodel=hatch_link\nfirmware_version=1.0.0\nselected_cipher_suite=p256-hkdf-sha256-aes-gcm-v1\npairing_auth=none\npairing_auth_epoch=0\npairing_policy=confirm_app\nconfirm_timeout_seconds=0\nmobile_pub=BGsX0fLhLEJH-Lzm5WOkQPJ3A32BLeszoPShOUXYmMKWT-NC4v4af5uO5-tKfA-eFivOM1drMV7Oy7ZAaDe_UfU\ndevice_pub=BHzyexiNA09-ilI4AwS1GsPAiWnid_IbNaYLSPxHZpl4B3dVENuO0EApPZrGn3Qw27p9reY86YIpngS3nSJ4c9E\nmobile_nonce=AAECAwQFBgcICQoLDA0ODw\ndevice_nonce=EBESExQVFhcYGRobHB0eHw"},
    {"community_gadget_v5", true, 0, "confirm_press",
     "hatch-link:02:00:00:00:00:01", "gadget-000001", "02:00:00:00:00:01", "1.0.0",
     "BGsX0fLhLEJH-Lzm5WOkQPJ3A32BLeszoPShOUXYmMKWT-NC4v4af5uO5-tKfA-eFivOM1drMV7Oy7ZAaDe_UfU",
     "BHzyexiNA09-ilI4AwS1GsPAiWnid_IbNaYLSPxHZpl4B3dVENuO0EApPZrGn3Qw27p9reY86YIpngS3nSJ4c9E",
     "AAECAwQFBgcICQoLDA0ODw", "EBESExQVFhcYGRobHB0eHw",
     "hatch-link-pairing-v5\nversion=5\ninitiator_role=mobile\nresponder_role=link\ndevice_id=hatch-link:02:00:00:00:00:01\nnode_id=gadget-000001\nmac=02:00:00:00:00:01\nmodel=hatch_link\nfirmware_version=1.0.0\nselected_cipher_suite=p256-hkdf-sha256-aes-gcm-v1\npairing_auth=none\npairing_auth_epoch=0\npairing_policy=confirm_press\nconfirm_timeout_seconds=60\nmobile_pub=BGsX0fLhLEJH-Lzm5WOkQPJ3A32BLeszoPShOUXYmMKWT-NC4v4af5uO5-tKfA-eFivOM1drMV7Oy7ZAaDe_UfU\ndevice_pub=BHzyexiNA09-ilI4AwS1GsPAiWnid_IbNaYLSPxHZpl4B3dVENuO0EApPZrGn3Qw27p9reY86YIpngS3nSJ4c9E\nmobile_nonce=AAECAwQFBgcICQoLDA0ODw\ndevice_nonce=EBESExQVFhcYGRobHB0eHw"},
    {"community_app_gadget_v5", true, 0, "confirm_app",
     "hatch-link:02:00:00:00:00:01", "gadget-000001", "02:00:00:00:00:01", "1.0.0",
     "BGsX0fLhLEJH-Lzm5WOkQPJ3A32BLeszoPShOUXYmMKWT-NC4v4af5uO5-tKfA-eFivOM1drMV7Oy7ZAaDe_UfU",
     "BHzyexiNA09-ilI4AwS1GsPAiWnid_IbNaYLSPxHZpl4B3dVENuO0EApPZrGn3Qw27p9reY86YIpngS3nSJ4c9E",
     "AAECAwQFBgcICQoLDA0ODw", "EBESExQVFhcYGRobHB0eHw",
     "hatch-link-pairing-v5\nversion=5\ninitiator_role=mobile\nresponder_role=link\ndevice_id=hatch-link:02:00:00:00:00:01\nnode_id=gadget-000001\nmac=02:00:00:00:00:01\nmodel=hatch_link\nfirmware_version=1.0.0\nselected_cipher_suite=p256-hkdf-sha256-aes-gcm-v1\npairing_auth=none\npairing_auth_epoch=0\npairing_policy=confirm_app\nconfirm_timeout_seconds=0\nmobile_pub=BGsX0fLhLEJH-Lzm5WOkQPJ3A32BLeszoPShOUXYmMKWT-NC4v4af5uO5-tKfA-eFivOM1drMV7Oy7ZAaDe_UfU\ndevice_pub=BHzyexiNA09-ilI4AwS1GsPAiWnid_IbNaYLSPxHZpl4B3dVENuO0EApPZrGn3Qw27p9reY86YIpngS3nSJ4c9E\nmobile_nonce=AAECAwQFBgcICQoLDA0ODw\ndevice_nonce=EBESExQVFhcYGRobHB0eHw"},
};
