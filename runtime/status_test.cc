#include "runtime/status.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE ("COMBINE_STATUS", "[Status]") {
    STATUS Status = 0;

    //
    // Test all possible combinations of severity, user-defined, facility, and error code.
    //
    // Apparently i made so many errors in the implementation of this macro that i had to write a test for it.
    //

    //
    // Severity
    //
    SECTION ("STATUS_SEVERITY_SUCCESS") {
        Status = COMBINE_STATUS (STATUS_SEVERITY_SUCCESS, 0, STATUS_FACILITY_GENERIC, 0x00);

        REQUIRE (STATUS_SEVERITY (Status) == STATUS_SEVERITY_SUCCESS);
        REQUIRE (Status == 0b00000000000000000000000000000000);
    }

    SECTION ("STATUS_SEVERITY_INFORMATIONAL") {
        Status = COMBINE_STATUS (STATUS_SEVERITY_INFORMATIONAL, 0, STATUS_FACILITY_GENERIC, 0x00);

        REQUIRE (STATUS_SEVERITY (Status) == STATUS_SEVERITY_INFORMATIONAL);
        REQUIRE (Status == 0b01000000000000000000000000000000);
    }

    SECTION ("STATUS_SEVERITY_WARNING") {
        Status = COMBINE_STATUS (STATUS_SEVERITY_WARNING, 0, STATUS_FACILITY_GENERIC, 0x00);

        REQUIRE (STATUS_SEVERITY (Status) == STATUS_SEVERITY_WARNING);
        REQUIRE (Status == 0b10000000000000000000000000000000);
    }

    SECTION ("STATUS_SEVERITY_ERROR") {
        Status = COMBINE_STATUS (STATUS_SEVERITY_ERROR, 0, STATUS_FACILITY_GENERIC, 0x00);

        REQUIRE (STATUS_SEVERITY (Status) == STATUS_SEVERITY_ERROR);
        REQUIRE (Status == 0b11000000000000000000000000000000);
    }

    //
    // User-defined
    //
    SECTION ("STATUS_USERDEFINED") {
        Status = COMBINE_STATUS (STATUS_SEVERITY_SUCCESS, 1, STATUS_FACILITY_GENERIC, 0x00);

        REQUIRE (STATUS_USER_DEFINED (Status) == 1);
        REQUIRE (Status == 0b00100000000000000000000000000000);
    }

    //
    // Facility
    //
    SECTION ("STATUS_FACILITY") {
        Status = COMBINE_STATUS (STATUS_SEVERITY_SUCCESS, 0, 0x1234, 0x00);

        REQUIRE (STATUS_FACILITY (Status) == 0x1234);
    }

    //
    // Error code
    //
    SECTION ("STATUS_ERROR_CODE") {
        Status = COMBINE_STATUS (STATUS_SEVERITY_SUCCESS, 0, STATUS_FACILITY_GENERIC, 0x1234);

        REQUIRE (STATUS_ERROR_CODE (Status) == 0x1234);
    }

    //
    // ALL
    //
    SECTION ("ALL") {
        Status = COMBINE_STATUS (STATUS_SEVERITY_ERROR, 1, 0x1234, 0x5678);

        REQUIRE (STATUS_SEVERITY (Status) == STATUS_SEVERITY_ERROR);
        REQUIRE (STATUS_USER_DEFINED (Status) == 1);
        REQUIRE (STATUS_FACILITY (Status) == 0x1234);
        REQUIRE (STATUS_ERROR_CODE (Status) == 0x5678);
    }

    SECTION ("Compound expressions and out-of-range masking") {
        Status = COMBINE_STATUS (1 + 1, 0 + 1, 0x100 + 0x20, 0x2000 + 0x34);

        REQUIRE (STATUS_SEVERITY (Status) == 2);
        REQUIRE (STATUS_USER_DEFINED (Status) == 1);
        REQUIRE (STATUS_FACILITY (Status) == 0x120);
        REQUIRE (STATUS_ERROR_CODE (Status) == 0x2034);

        // Out-of-range values must be masked and not bleed into adjacent fields.
        Status = COMBINE_STATUS (0xFF, 0xFF, 0xFFFF, 0x1FFFF);

        REQUIRE (STATUS_SEVERITY (Status) == 0x3);
        REQUIRE (STATUS_USER_DEFINED (Status) == 0x1);
        REQUIRE (STATUS_FACILITY (Status) == 0x1FFF);
        REQUIRE (STATUS_ERROR_CODE (Status) == 0xFFFF);
    }
}

TEST_CASE ("QUICK_CHECK", "[Status]") {
    STATUS  Status      = STATUS_SUCCESS;
    BOOLEAN ReachedExit = FALSE;
    BOOLEAN PassedIf    = FALSE;

    if (false) {
        QUICK_CHECK (STATUS_FAILURE);
    }

    PassedIf = TRUE;

Exit:
    ReachedExit = TRUE;
    REQUIRE (PassedIf);
    REQUIRE (ReachedExit);
    REQUIRE (Status == STATUS_SUCCESS);
}
