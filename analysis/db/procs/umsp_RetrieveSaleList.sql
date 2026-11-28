-- ===========================================================
-- Title		:	umsp_RetrieveSaleList
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2011-12-06
-- Description	:	Æ¯Á¤ Ä³¸¯ÅÍÀÇ ÆÇ¸Å Á¤º¸¸¦ Á¶È¸ (°ü¸®ÀÚ¿ë)
-- ===========================================================
CREATE PROCEDURE dbo.umsp_RetrieveSaleList
(
	@SellerPCID		BIGINT
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1;
	
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		-- Parameter validity check
		IF	(	ISNULL(@SellerPCID, -1) <= 0	)
			RAISERROR(N'invalid parameter, sellerPcId:0x%I64X', 16, @ERR_FAILURE, @SellerPCID);
		
		BEGIN
			SELECT	Sale.SaleID,
					Sale.SaleType,
					Sale.SalePrice,
					Sale.TopBidPrice,
					Sale.RegistrationTime,
					Sale.SaleExpirationTime,
					Item.ItemType,
					Item.InstanceID,
					Item.DataID,
					Item.[Level],
					Item.[Exp],
					Item.Amount,
					Item.ItemXmlData
			FROM	(
						SELECT	SaleID,
								SaleType,
								SalePrice,
								ISNULL(TopBidPrice, 0) TopBidPrice,
								RegistrationTime,
								SaleExpirationTime
						FROM	dbo.Sale
						WITH	(READUNCOMMITTED, INDEX(IX_Sale_SaleStatus_SellerPCID_SaleID))
						WHERE	SaleStatus = 2	-- ÆÇ¸Å Áß
						AND		SellerPCID = @SellerPCID
					)	Sale
					INNER LOOP JOIN
					(
						SELECT	SaleID,
								ItemType,
								InstanceID,
								DataID,
								[Level],
								[Exp],
								Amount,
								CAST(ItemXmlData AS NVARCHAR(1024))	ItemXmlData
						FROM	dbo.SaleItem
						WITH	(READUNCOMMITTED)
					)	Item
					ON	Item.SaleID	= Sale.SaleID;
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
