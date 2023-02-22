/**************************************************************************/
/*!
@file     dial.h
@author   Stuart Feichtinger
@license  MIT (see license.txt)

Library to get and set dial number while handling rollover.


@section  HISTORY
v0.0.1 - First release

*/
/**************************************************************************/

#pragma once

#include "Arduino.h"

class Dial {
    public:
    
    Dial(int minVal, int maxVal, int currentVal);

    int 
        current( void ) const,
        turnCW(int amount),
        turnCCW(int amount);

private:
	
	int 
        _handleRollover(int value);
		
    int 
        _minVal, 
        _maxVal, 
        _currentVal;

};