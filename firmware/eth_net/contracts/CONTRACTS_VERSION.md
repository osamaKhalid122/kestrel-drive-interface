# WP5 contract copies (read-only inputs)

Baseline: contracts v1.2, the frozen baseline. Re-copied 2026-12-28 13:0x PKT and checked against the v1.2 manifest. v1.2 is additive on v1.1; eth_if.h is identical in both.

| Copy | sha256 (WP5 copy) | matches lead folder | matches v1.2 manifest |
|---|---|---|---|
| contracts/include/bsp_config.h | 41a0ae30e44227619f321658b29493bc3b1ad8ede4ea98db85a6806f82f21a15 | n/a, WP1 header | n/a |
| contracts/include/can_inv_if.h | 9e35b620a51bb7041ce8b5d473314161db814afd21159ada8d4c0c4ec4bbc438 | yes | yes |
| contracts/include/eth_if.h | 7b91076daddad240152458bd04db6c0a597393fc6f5bf038c4948eb92e951ed9 | yes | yes |
| contracts/include/osal.h | ccbbc22280ddc5db9b61516868b6708dea8ea6ab3331314d0d71643fafd04a2f | yes | yes |
| contracts/include/service_port_if.h | 074932c6be80a5327314a1dab3cad336cac899a64fc561c521f7aa35e0acd474 | yes | yes |
| contracts/include/supervision_if.h | df5a3765e5a8be48016826a86d0ac7cd336c5e7b3a9c350982cde2a844dbee1c | yes | yes |
| contracts/include/telemetry_if.h | 18ff3b42d49789d8ed327a18966f1fc58e134cf54ff677beca3d4ec9cb2675a7 | yes | yes |
| contracts/include/vbat_telemetry_if.h | bd3f604834d57fec97925997596bf5acacd9907a652a2f4e289a1ec5542439ba | yes | yes |
| contracts/stubs/contract_stubs.h | b3375ee1fb3eb55dee1c4be251e639d55ae63d42caa6129ca6402cff1d47e3b6 | yes | yes |
| contracts/stubs/eth_if_stub.c | 8c662ec77dcfe9f2504f8ec54d58669fbd7f867d7e7fa24437742f62ca40bc0e | yes | yes |
| contracts/stubs/osal_stub.c | 39c1d2c9946145b0bd473e9d28ac8725c3f12ba7652f75c64ec79a02c22796a7 | yes | yes |
| contracts/stubs/supervision_if_stub.c | 7aa33f877ebcfd72ae7b7beadfa5be6cf283abb60d3ceebbf2d4f6b9d4d2be3a | yes | yes |
