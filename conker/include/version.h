#ifndef VERSION_H
#define VERSION_H

/*
 * The ROM versions that this source tree builds, in the order of their build dates (the date and time
 * that each ROM's crash screen prints). conker/Makefile passes -DVERSION=VERSION_<V> for the version
 * that it builds (make VERSION=us|eu|debug|ects). Code that differs between versions tests VERSION:
 *
 *     #if VERSION >= VERSION_US     code that US has and the older builds do not (EU has it too)
 *     #if VERSION == VERSION_EU     code that only EU has
 *
 * A file that tests VERSION includes this header (tools/warncheck.py checks it): without it, every
 * VERSION_ name is 0 to the preprocessor and each test is quietly true or false in every version.
 * CONTRIBUTING.md, "Versions", has the rules for #if.
 */
#define VERSION_ECTS  1 /* Aug 26 2000 15:45:59: the ECTS show build */
#define VERSION_DEBUG 2 /* Oct 25 2000 22:45:59: the debug prototype */
#define VERSION_US    3 /* Dec 19 2000 09:57:42: the North American release */
#define VERSION_EU    4 /* Jan 31 2001 13:29:42: the European release */

#ifndef VERSION
#error "VERSION is not defined: conker/Makefile passes -DVERSION=VERSION_<V>"
#endif

#endif
