/**************************************************************************/
/*!
@file     dial.cpp
@author   Stuart Feichtinger
@license  MIT (see license.txt)

Library to get and set dial number while handling rollover.


@section  HISTORY
v0.0.1 - First release

*/
/**************************************************************************/

#include "dial.h"

Dial::Dial(int minVal, int maxVal, int currentVal) {
		this->_minVal = minVal;
		this->_maxVal = maxVal;
		this->_currentVal = currentVal;
	}

int Dial::_handleRollover(int value) {
		if(abs(value) > (_maxVal+1)){
			value %= _maxVal+1;
		}
		if (value < _minVal) {
			return _maxVal - (_minVal - value) + 1;
		}
		else if (value > _maxVal) {
			return _minVal + (value - _maxVal) - 1;
		}
		else {
			return value;
		}
	}

	
int Dial::current( void ) const{
		return _currentVal;
	}
	
int Dial::turnCW(int amount) {
		int newValue = _currentVal - amount;
		_currentVal = _handleRollover(newValue);
		return _currentVal;
	}
	
int Dial::turnCCW(int amount) {
		int newValue = _currentVal + amount;
		_currentVal = _handleRollover(newValue);
		return _currentVal;
	}
