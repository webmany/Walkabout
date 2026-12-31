/* Ptr - move the Amiga mouse pointer and click, for scripted testing.
 *
 *   Ptr X Y            move the pointer to (X, Y) on the front screen
 *   Ptr X Y CLICK      move there and click the left button
 *   Ptr X Y SCLICK     the same with Shift held
 *   Ptr X Y RDOWN      move there and press the right (menu) button
 *   Ptr X Y RUP        move there and release it (picks a menu item)
 *   Ptr X Y LDOWN      move there and press the left button (to drag)
 *   Ptr X Y LUP        move there and release it
 *
 * Events go through input.device, so programs see them exactly like
 * real mouse input.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <exec/types.h>
#include <exec/io.h>
#include <devices/input.h>
#include <devices/inputevent.h>
#include <intuition/intuitionbase.h>

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>

extern struct IntuitionBase *IntuitionBase;

static void send(struct IOStdReq *io, struct InputEvent *ev)
{
    io->io_Command = IND_WRITEEVENT;
    io->io_Data = ev;
    io->io_Length = sizeof(*ev);
    io->io_Flags = 0;
    DoIO((struct IORequest *)io);
}

static void button(struct IOStdReq *io, UWORD code, UWORD qual)
{
    struct InputEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.ie_Class = IECLASS_RAWMOUSE;
    ev.ie_Code = code;
    ev.ie_Qualifier = IEQUALIFIER_RELATIVEMOUSE | qual;
    send(io, &ev);
}

int main(int argc, char **argv)
{
    struct MsgPort *port;
    struct IOStdReq *io;
    struct InputEvent ev;
    struct IEPointerPixel pp;
    int rc = RETURN_FAIL;

    if (argc < 3) {
        printf("Usage: Ptr X Y [CLICK|SCLICK|RDOWN|RUP|LDOWN|LUP]\n");
        return RETURN_ERROR;
    }
    if (!(port = CreateMsgPort()))
        return RETURN_FAIL;
    if ((io = (struct IOStdReq *)CreateIORequest(port, sizeof(*io))) != NULL) {
        if (OpenDevice((CONST_STRPTR)"input.device", 0, (struct IORequest *)io, 0) == 0) {
            memset(&pp, 0, sizeof(pp));
            pp.iepp_Screen = IntuitionBase->FirstScreen;
            pp.iepp_Position.X = (WORD)atoi(argv[1]);
            pp.iepp_Position.Y = (WORD)atoi(argv[2]);

            memset(&ev, 0, sizeof(ev));
            ev.ie_Class = IECLASS_NEWPOINTERPOS;
            ev.ie_SubClass = IESUBCLASS_PIXEL;
            ev.ie_Code = IECODE_NOBUTTON;
            ev.ie_EventAddress = &pp;
            send(io, &ev);

            if (argc > 3) {
                char a = argv[3][0] | 0x20, b = argv[3][1] | 0x20;
                Delay(5);
                if (a == 'c' || (a == 's' && b == 'c')) {
                    UWORD q = a == 's' ? IEQUALIFIER_LSHIFT : 0;
                    button(io, IECODE_LBUTTON, q);
                    Delay(5);
                    button(io, IECODE_LBUTTON | IECODE_UP_PREFIX, q);
                } else if (a == 'r' && b == 'd') {
                    button(io, IECODE_RBUTTON, 0);
                } else if (a == 'r' && b == 'u') {
                    button(io, IECODE_RBUTTON | IECODE_UP_PREFIX, 0);
                } else if (a == 'l' && b == 'd') {
                    button(io, IECODE_LBUTTON, 0);
                } else if (a == 'l' && b == 'u') {
                    button(io, IECODE_LBUTTON | IECODE_UP_PREFIX, 0);
                }
            }
            CloseDevice((struct IORequest *)io);
            rc = RETURN_OK;
        }
        DeleteIORequest((struct IORequest *)io);
    }
    DeleteMsgPort(port);
    return rc;
}
