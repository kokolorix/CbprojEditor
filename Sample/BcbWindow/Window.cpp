//---------------------------------------------------------------------------

#include <vcl.h>
#pragma hdrstop

#include "Window.h"
//---------------------------------------------------------------------------
#pragma package(smart_init)
#pragma resource "*.dfm"
TWindow1 *Window1;
//---------------------------------------------------------------------------
__fastcall TWindow1::TWindow1(TComponent* Owner)
	: TForm(Owner)
{
}
//---------------------------------------------------------------------------
void __fastcall TWindow1::Button1Click(TObject *Sender)
{
  ::OutputDebugString(L"Hallo");
}
//---------------------------------------------------------------------------

