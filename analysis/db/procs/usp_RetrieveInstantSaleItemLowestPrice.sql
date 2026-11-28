-- ===========================================================
-- Title		:	usp_RetrieveInstantSaleItemLowestPrice
-- Author		:	ÀÌ¿µÇö / Young-Hyeon Lee (twentyh@ncsoft.com)
-- Create date	:	2014-02-28
-- Description	:	ItemDataID·Î Áï½ÃÆÇ¸Å ¾ÆÀÌÅÛ °³´ç ÃÖÀú°¡ Á¶È¸
-- ===========================================================
CREATE PROCEDURE dbo.usp_RetrieveInstantSaleItemLowestPrice
(
	@ItemDataID		INT,
	@LowestPrice	BIGINT		OUTPUT
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	SET	@LowestPrice = 0;

	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1;
	
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		-- Parameter validity check
		IF	(ISNULL(@ItemDataID, -1) <= 0)
			RAISERROR(N'invalid parameter, itemDataId:%d', 16, @ERR_FAILURE, @ItemDataID);
		
		BEGIN
  			SELECT	TOP(1)
  					@LowestPrice = UnitPrice
			FROM	dbo.IndexForSearch
			WITH	(READUNCOMMITTED, INDEX(IX_IndexForSearch_SaleType_DataID_UnitPrice_IndexID))
			WHERE	SaleType	= 2		-- instant sale
			AND		DataID		= @ItemDataID
			ORDER BY SaleType ASC, DataID ASC, UnitPrice ASC, IndexID ASC;
		END

		RETURN	@ERR_SUCCESS;
	END TRY
	BEGIN CATCH
		IF	(XACT_STATE() != 0 AND @INIT_TRANCOUNT = 0)	BEGIN
			ROLLBACK;
			EXEC dbo.usp_LogError;
		END
		
		DECLARE	@ERR_NUMBER		INT				= ERROR_NUMBER(),
				@ERR_SEVERITY	INT				= ERROR_SEVERITY(),
				@ERR_STATE		INT				= ERROR_STATE(),
				@ERR_PROCEDURE	NVARCHAR(126)	= ERROR_PROCEDURE(),
				@ERR_MESSAGE	NVARCHAR(2048)	= ERROR_MESSAGE(),
				@ERR_CODE		INT				= @ERR_FAILURE;
		
		IF	(@ERR_NUMBER >= 50000)	BEGIN
			IF	(@ERR_PROCEDURE = OBJECT_NAME(@@PROCID))
				SET	@ERR_CODE = @ERR_STATE;
		END
		
		IF	(@@NESTLEVEL = 1)
			RAISERROR(N'[%s], %s', @ERR_SEVERITY, @ERR_CODE, @ERR_PROCEDURE, @ERR_MESSAGE);
		ELSE
			RAISERROR(@ERR_MESSAGE, @ERR_SEVERITY, @ERR_CODE);
		
		RETURN	@ERR_CODE;
	END CATCH
END
