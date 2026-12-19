xcopy .\..\Bin\*.lib ..\..\Editor\Bin /y /d /s
xcopy .\..\Bin\*.dll ..\..\Editor\Bin /y /d /s
xcopy .\..\Bin\*.lib ..\..\Client\Bin /y /d /s
xcopy .\..\Bin\*.dll ..\..\Client\Bin /y /d /s
if exist "..\..\Elancia\ElanciaSeamless" xcopy .\..\Bin\*.lib "..\..\Elancia\ElanciaSeamless\bin" /y /d /s /i
if exist "..\..\Elancia\ElanciaSeamless" xcopy .\..\Bin\*.dll "..\..\Elancia\ElanciaSeamless\bin" /y /d /s /i
if exist "..\..\Elancia\ElanciaSeamless" xcopy .\..\Bin\*.lib "..\..\Elancia\ElanciaSeamless\bin" /y /d /s /i
if exist "..\..\Elancia\ElanciaSeamless" xcopy .\..\Bin\*.dll "..\..\Elancia\ElanciaSeamless\bin" /y /d /s /i
xcopy .\..\Bin\Resource\*.* ..\..\Editor\Bin\Resource\ /y /d /s
xcopy .\..\Bin\Resource\*.* ..\..\Client\Bin\Resource\ /y /d /s