#pragma once

#include "UnitTest.h"

class DuoOperationalActionsTest : public UnitTest
{
    Q_OBJECT

private slots:
    void _followAndLocateRequestsAreDistinct();
};
